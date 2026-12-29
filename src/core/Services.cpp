#include "core/Services.h"

#include "core/EngineOptions.h"

#include <QCryptographicHash>
#include <QJsonDocument>

#include <algorithm>

namespace mse {
namespace {

/// Without a backend given by a test, uses the integrated engine.
template <typename Backend> std::unique_ptr<Backend> orElse(std::unique_ptr<Backend> given, std::unique_ptr<Backend> (*create)(), bool real)
{
    return given || !real ? std::move(given) : create();
}

} // namespace

Services::Services(const Paths& paths) : Services(paths, Dependencies{})
{
}

Services::Services(const Paths& paths, Dependencies dependencies)
    : m_paths(paths), m_realEngines(!dependencies.http), m_settings(Settings::load(paths.config)),
      m_tor(orElse(std::move(dependencies.tor), createTorBackend, m_realEngines), paths.data + QStringLiteral("/tor"), [this] { return torOptions(settings()); }),
      m_i2p(orElse(std::move(dependencies.i2p), createI2pBackend, m_realEngines), paths.data + QStringLiteral("/i2p"), [this] { return i2pOptions(settings()); }),
      m_hyphanetNode(orElse(std::move(dependencies.hyphanet), createHyphanetBackend, m_realEngines), paths.data + QStringLiteral("/hyphanet"),
                     [this] { return hyphanetOptions(settings()); }),
      m_network(dependencies.http ? std::move(dependencies.http)
                                  : std::make_unique<CurlHttpClient>([this] { return settings().networkOptions(); },
                                                                     [this](const std::stop_token& stop) { return m_tor.port(stop); },
                                                                     [this](const std::stop_token& stop) -> Result<quint16> {
                                                                         const Settings s = settings();
                                                                         if (s.torForEverything) {
                                                                             return fail(ErrorCode::Blocked, QStringLiteral("I2P cannot be used while everything must go through Tor"));
                                                                         }
                                                                         if (!s.i2pEnabled) {
                                                                             return fail(ErrorCode::Unavailable, QStringLiteral("Enable the I2P network in the settings first"));
                                                                         }
                                                                         return m_i2p.port(stop);
                                                                     },
                                                                     &m_traffic)),
      m_secrets(dependencies.secrets ? std::move(dependencies.secrets) : SecretStore::create()),
      m_http(*m_network, [this] { return settings().networkOptions(); }),
      m_sessions(m_http),
      m_downloads(createDownloads(orElse(std::move(dependencies.ed2k), createEd2kBackend, m_realEngines))),
      m_ledger(paths.data + QStringLiteral("/agents.json")), m_agents{m_ledger, [this] { return settings().agentMonthlyLimit; }},
      m_capsules(dependencies.capsules ? std::move(dependencies.capsules)
                                       : createCapsuleTransport([this] { return settings().networkOptions(); },
                                                                [this](const std::stop_token& stop) { return m_tor.port(stop); }, &m_traffic),
                 paths.data + QStringLiteral("/capsules.json")),
      m_hyphanet(m_http, [this] {
          const Settings s = settings();
          return HyphanetOptions{s.hyphanetEnabled, QUrl(s.hyphanetUrl), std::chrono::minutes(s.hyphanetMinutes), s.hyphanetMaxMiB};
      }, [this](const std::stop_token& stop) -> Result<QUrl> {
          if (!usesHyphanetNode()) {
              return QUrl(settings().hyphanetUrl);
          }
          if (settings().torForEverything) {
              return fail(ErrorCode::Blocked, QStringLiteral("Hyphanet cannot be used while everything must go through Tor"));
          }
          const auto port = m_hyphanetNode.port(stop);
          return port ? Result<QUrl>(QUrl(QStringLiteral("http://127.0.0.1:%1").arg(*port))) : std::unexpected(port.error());
      }),
      m_models(orElse(std::move(dependencies.llm), createLlmBackend, m_realEngines), *m_network, paths.data + QStringLiteral("/models")),
      m_factory(m_sessions, m_downloads->ed2k(), &m_agents, &m_capsules, &m_hyphanet), m_sources(paths.config, paths.data),
      m_engine(m_factory, *m_secrets), m_monitor([this](const Source& agent, std::stop_token stop) { return checkAgent(agent, std::move(stop)); }),
      m_watcher(m_http, m_paths.data + QStringLiteral("/watch.json"))
{
    m_sources.load();
    if (auto database = Database::open(paths.data + QStringLiteral("/library.sqlite"))) {
        m_database = std::move(*database);
    } else {
        qWarning("%s", qPrintable(database.error().message));
    }
    apply();
}

std::unique_ptr<Downloads> Services::createDownloads(std::unique_ptr<Ed2kBackend> backend)
{
    auto files = std::make_unique<HttpDownloader>(
        m_sessions, // The files of a site need the account of its search.
        [this] {
            const Settings s = settings();
            return HttpDownloadOptions{s.finishedFolder(), s.partialFolder(), s.parallelDownloads, qint64{s.fileMaxDownload} * 1024};
        },
        m_paths.data + QStringLiteral("/files.json"));
    auto torrents = std::make_unique<TorrentEngine>(
        m_sessions,
        [this] {
            return torrentOptions(settings(), QDateTime::currentDateTime());
        },
        m_paths.data + QStringLiteral("/torrents"));
    auto ed2k = std::make_unique<Ed2kEngine>(
        std::move(backend), m_http,
        [this] {
            return ed2kOptions(settings(), QDateTime::currentDateTime());
        },
        [this](std::stop_token stop) { return ServerListSync(m_http).download(settings().serverLists, std::move(stop)).servers; },
        m_paths.data + QStringLiteral("/ed2k"));
    return std::make_unique<Downloads>(std::move(files), std::move(torrents), std::move(ed2k),
                                       std::make_unique<MediaEngine>(
                                           [this] {
                                               const Settings s = settings();
                                               return MediaOptions{!s.torForEverything, s.mediaProgram, s.finishedFolder(), s.partialFolder(), s.mediaContent, s.mediaAudioFormat, s.mediaVideoFormat, s.mediaQuality};
                                           },
                                           m_paths.data + QStringLiteral("/media.json")),
                                       m_paths.data);
}

Settings Services::settings() const
{
    const QMutexLocker lock(&m_mutex);
    return m_settings;
}

Status Services::setSettings(const Settings& settings)
{
    {
        const QMutexLocker lock(&m_mutex);
        if (m_settings.torForEverything != settings.torForEverything) {
            m_sessions.clear(); // Else the cookies would link both addresses of the user.
        }
        m_settings = settings;
    }
    apply();
    m_downloads->applyOptions();
    return settings.save(m_paths.config);
}

void Services::apply()
{
    const Settings s = settings();
    m_engine.setOptions({s.parallelSearches, s.pauseAfterFailures, std::chrono::minutes(s.pauseMinutes)});
    if (!s.torEnabled && !s.torForEverything) {
        m_tor.pause();
    }
    if (!s.i2pEnabled || s.torForEverything) {
        m_i2p.pause();
    }
    if (!isAllowed(SourceGroup::Hyphanet) || !s.hyphanetIntegrated) {
        m_hyphanetNode.pause();
    }
    m_tor.applyOptions();
    m_reduced = isReduced(s, QDateTime::currentDateTime());
    m_downloads->setSmoothing({s.smoothDownload, qint64{s.smoothDownloadSpeed} * 1024, s.smoothReaction},
                              {s.smoothUpload, qint64{s.smoothUploadSpeed} * 1024, s.smoothReaction});
    if (m_database && s.historyDays > 0) {
        if (const auto done = m_database->deleteHistoryBefore(QDateTime::currentDateTime().addDays(-s.historyDays)); !done) {
            qWarning("%s", qPrintable(done.error().message));
        }
    }
}

void Services::applySchedule()
{
    if (const bool reduced = isReduced(settings(), QDateTime::currentDateTime()); reduced != std::exchange(m_reduced, reduced)) {
        m_downloads->applyOptions();
    }
}

void Services::readTraffic()
{
    const auto [torIn, torOut] = m_tor.traffic();
    m_traffic.set(Channel::Tor, {.received = torIn, .sent = torOut});
    const auto i2p = m_i2p.state();
    m_traffic.set(Channel::I2p, {.received = i2p.received, .sent = i2p.sent});
    const auto torrents = m_downloads->torrents().traffic();
    m_traffic.set(Channel::Torrent, {.received = torrents.received, .sent = torrents.sent});
    m_traffic.set(Channel::Dht, {torrents.searchReceived, torrents.searchSent, torrents.searchPacketsIn, torrents.searchPacketsOut, 0, true});
    const auto ed2k = m_downloads->ed2k().status();
    m_traffic.set(Channel::Ed2k, {.received = ed2k.received, .sent = ed2k.sent});
    const auto hyphanet = m_hyphanetNode.state();
    m_traffic.set(Channel::Hyphanet, {.received = hyphanet.received, .sent = hyphanet.sent});
}

Result<QString> Services::checkHyphanet(std::stop_token stop)
{
    return m_hyphanet.version(std::move(stop));
}

QList<Source> Services::sourcesFor(const SearchQuery& query) const
{
    const Settings s = settings();
    QList<Source> selected;
    for (const auto& source : m_sources.sources()) {
        const bool available = (source.kind != SourceKind::Ed2k || (s.ed2kEnabled && !s.torForEverything)) &&
                               (source.kind != SourceKind::Agent || (abilitiesOf(source).search && (s.agentsEnabled || source.isLocal()))) &&
                               (!source.isOnion() || s.torEnabled) && (!source.isI2p() || (s.i2pEnabled && !s.torForEverything)) &&
                               (source.kind != SourceKind::Hyphanet || isAllowed(SourceGroup::Hyphanet)) &&
                               (source.kind != SourceKind::Link || s.showLinks) &&
                               (source.rights != QLatin1String("unverified") || !s.hideUnverified);
        // The choice of a subject is an explicit request for its sources.
        const bool wanted = query.topic.isEmpty() ? source.enabled : source.topic == query.topic;
        if (wanted && available &&
            (query.groups.isEmpty() || query.groups.contains(groupId(source.group))) && source.accepts(query)) {
            selected.append(source);
        }
    }
    return selected;
}

bool Services::isAllowed(SourceGroup group) const
{
    const Settings s = settings();
    switch (group) {
    case SourceGroup::Emule: return s.ed2kEnabled && !s.torForEverything;
    case SourceGroup::Onion: return s.torEnabled;
    case SourceGroup::I2p: return s.i2pEnabled && !s.torForEverything;
    case SourceGroup::Hyphanet: return s.hyphanetEnabled && !(s.torForEverything && usesHyphanetNode());
    case SourceGroup::Ai: return s.agentsEnabled;
    default: return true;
    }
}

int Services::enabledIn(SourceGroup group) const
{
    return int(std::ranges::count_if(m_sources.sources(), [group](const Source& source) { return source.group == group && source.enabled; }));
}

QList<WatchTarget> Services::watchedSites(bool onlyEnabled, std::optional<SourceGroup> group) const
{
    const bool tor = settings().torEnabled;
    const bool i2p = isAllowed(SourceGroup::I2p);
    QList<WatchTarget> targets;
    QHash<QString, qsizetype> known;
    for (const auto& source : m_sources.sources()) {
        // The simple tests come first: the next ones read the address of the source.
        if ((onlyEnabled && !source.enabled) || (group && source.group != *group) || source.kind == SourceKind::Agent || source.kind == SourceKind::Capsule) {
            continue;
        }
        const QString host = source.host().toLower();
        if (host.isEmpty() || source.isLocal() || (source.isOnion() && !tor) || (source.isI2p() && !i2p)) {
            continue;
        }
        const bool reviewed = source.verified.isValid() && source.origin != SourceOrigin::User;
        if (const auto it = known.constFind(host); it != known.cend()) {
            targets[*it].reviewed |= reviewed;
            continue;
        }
        known.insert(host, targets.size());
        const QString scheme = source.isOnion() || source.isI2p() || source.url.startsWith(QLatin1String("http:")) ? QStringLiteral("http://") : QStringLiteral("https://");
        targets.append({host, source.name, QUrl(scheme + host + u'/'), false, reviewed});
    }
    return targets;
}

QList<WatchTarget> Services::watchedServerLists(bool onlyEnabled) const
{
    QList<WatchTarget> targets;
    const auto defaults = defaultServerLists();
    for (const auto& list : settings().serverLists) {
        if (list.enabled || !onlyEnabled) {
            const bool reviewed = std::ranges::find(defaults, list.url, &ServerListSource::url) != defaults.end();
            targets.append({list.url, list.name, QUrl(list.url), true, reviewed});
        }
    }
    return targets;
}

bool Services::isWatchDue() const
{
    const int days = settings().watchDays;
    const auto last = m_watcher.lastCheck();
    return days > 0 && (!last.isValid() || last.addDays(days) < QDateTime::currentDateTime());
}

void Services::search(SearchQuery query)
{
    const Settings s = settings();
    query.limit = s.resultsPerSource * (query.more + 1);
    query.network = query.network.isEmpty() ? s.ed2kNetwork : query.network;
    query.safeSearch = s.safeSearch == QLatin1String("off") ? 0 : s.safeSearch == QLatin1String("strict") ? 2 : 1;
    m_engine.start(query, {s.mergeDuplicates, s.boostTitles, s.strictFilters, s.minSeeders, s.excludedWords,
                           query.sortBy.isEmpty() ? s.sortBy : query.sortBy},
                   sourcesFor(query));
}

Status Services::checkAccount(const Source& source, std::stop_token stop)
{
    SearchContext context{source, {}, {}, std::move(stop)};
    auto credentials = m_secrets->read(SecretStore::keyFor(source));
    if (!credentials) {
        return std::unexpected(credentials.error());
    }
    if (credentials->isEmpty()) {
        return fail(ErrorCode::Auth, QStringLiteral("%1 needs credentials").arg(source.name));
    }
    if (source.auth == QLatin1String("form")) {
        return m_sessions.signIn(source, *credentials, context.stop, true);
    }
    context.credentials = std::move(*credentials);
    context.query.text = QStringLiteral("linux");
    const auto provider = m_factory.create(source.kind);
    const auto results = provider ? provider->search(context) : fail(ErrorCode::Unavailable, QStringLiteral("Unsupported source"));
    return results ? Status{} : std::unexpected(results.error());
}

Result<AgentClient::Check> Services::checkAgent(const Source& agent, std::stop_token stop)
{
    Credentials credentials;
    if (!agent.auth.isEmpty()) {
        auto stored = m_secrets->read(SecretStore::keyFor(agent));
        if (!stored) {
            return std::unexpected(stored.error());
        }
        credentials = std::move(*stored);
    }
    return AgentClient(m_http).check(agent, credentials, std::move(stop));
}

QList<Source> Services::assistantAgents() const
{
    QList<Source> agents;
    for (const auto& source : m_sources.sources()) {
        if (source.kind == SourceKind::Agent && abilitiesOf(source).answers) {
            agents.append(source);
        }
    }
    return agents;
}

std::optional<Source> Services::assistantAgent() const
{
    const Settings s = settings();
    const Source* agent = m_sources.find(s.assistantModel);
    const bool usable = agent && agent->kind == SourceKind::Agent && abilitiesOf(*agent).answers && (agent->isLocal() || s.agentsEnabled);
    return usable ? std::optional(*agent) : std::nullopt;
}

QString Services::assistantModel() const
{
    if (const auto agent = assistantAgent()) {
        return QStringLiteral("%1, %2").arg(agent->name, modelOf(*agent));
    }
    const QString id = m_models.isAvailable() ? m_models.choose(settings().assistantModel.section(u':', 1)) : QString();
    for (const auto& model : m_models.models()) {
        if (model.id == id) {
            return model.name;
        }
    }
    return {};
}

Assistant Services::assistant()
{
    // The choices are read now, in the main thread: the repository is not thread-safe.
    if (const auto agent = assistantAgent()) {
        return Assistant([this, agent = *agent](const ModelRequest& request, const std::stop_token& stop) -> Result<ModelAnswer> {
            Credentials credentials;
            if (!agent.auth.isEmpty()) {
                auto stored = m_secrets->read(SecretStore::keyFor(agent));
                if (!stored) {
                    return std::unexpected(stored.error());
                }
                credentials = std::move(*stored);
            }
            return m_agents.ask(m_http, agent, credentials, request, stop);
        });
    }
    const Settings s = settings();
    const QString model = m_models.isAvailable() ? m_models.choose(s.assistantModel.section(u':', 1)) : QString();
    if (model.isEmpty()) {
        return Assistant({});
    }
    const auto list = m_models.models();
    const auto chosen = std::ranges::find(list, model, &LocalModel::id);
    return Assistant([this, model, threads = s.llmThreads](const ModelRequest& request, const std::stop_token& stop) {
        return m_models.ask(model, request, threads, stop);
    }, chosen != list.end() && chosen->ranks);
}

Status Services::setAccount(const Source& source, const Credentials& credentials)
{
    m_sessions.forget(source);
    return m_secrets->write(SecretStore::keyFor(source), credentials);
}

bool Services::isSyncDue() const
{
    const Settings s = settings();
    return s.syncDays > 0 && (!s.lastSync.isValid() || s.lastSync.addDays(s.syncDays) < QDateTime::currentDateTime());
}

QList<Services::DownloadedCatalog> Services::downloadCatalogs(std::stop_token stop)
{
    QList<DownloadedCatalog> catalogs;
    for (const auto& address : settings().catalogUrls) {
        const QByteArray hash = QCryptographicHash::hash(address.toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
        HttpRequest request;
        request.url = QUrl(address);
        // The list of the sources decides where the searches go, so it must be authentic.
        auto response = request.url.scheme() == QLatin1String("https")
                            ? m_http.fetch(request, stop)
                            : fail(ErrorCode::Blocked, QStringLiteral("A catalog must use https"));
        catalogs.append({QString::fromLatin1(hash), address,
                         response ? Result<QByteArray>(response->body) : std::unexpected(response.error())});
    }
    return catalogs;
}

QStringList Services::storeCatalogs(const QList<DownloadedCatalog>& catalogs)
{
    QStringList lines;
    for (const auto& catalog : catalogs) {
        const auto stored = catalog.content ? m_sources.storeCatalog(catalog.name, *catalog.content)
                                            : Result<int>(std::unexpected(catalog.content.error()));
        lines.append(QStringLiteral("%1: %2").arg(QUrl(catalog.url).fileName(),
                                                  stored ? QStringLiteral("%1 sources").arg(*stored) : stored.error().message));
    }
    Settings s = settings();
    s.lastSync = QDateTime::currentDateTime(); // Also after a failure: the next try is not immediate.
    if (const auto saved = setSettings(s); !saved) {
        lines.append(saved.error().message);
    }
    return lines;
}

Result<DomainReport> Services::inspectDomain(const QUrl& site)
{
    return DomainInspector(m_http, !settings().torForEverything).inspect(site);
}

void Services::close()
{
    m_engine.cancel();
    m_http.close();
    m_monitor.close();
    m_watcher.close();
    m_downloads->close();
    m_tor.close();
    m_i2p.close();
    m_hyphanetNode.close();
}

Result<QString> Services::checkTor(std::stop_token stop)
{
    HttpRequest request;
    request.url = QUrl(QStringLiteral("https://check.torproject.org/api/ip"));
    request.viaTor = true;
    request.timeout = std::chrono::seconds(30);
    const auto response = m_http.fetch(request, stop);
    if (!response) {
        return std::unexpected(response.error());
    }
    const auto answer = QJsonDocument::fromJson(response->body).object();
    if (!answer[QStringLiteral("IsTor")].toBool()) {
        return fail(ErrorCode::Blocked, QStringLiteral("This proxy does not use the Tor network"));
    }
    return answer[QStringLiteral("IP")].toString();
}

} // namespace mse
