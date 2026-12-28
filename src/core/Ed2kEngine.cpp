#include "core/Ed2kEngine.h"

#include "core/Bandwidth.h"

#include "core/Files.h"

#include <QDir>
#include <QFile>
#include <QMap>
#include <QSet>

#include <algorithm>
#include <mutex>
#include <thread>

namespace mse {
namespace {

/// Contacts of the Kad network for the first connection. The engine then updates its own list.
constexpr char kNodes[] = "https://upd.emule-security.org/nodes.dat";
constexpr auto kConnectionLimit = std::chrono::seconds(20);

const QString kPrefix = QStringLiteral("ed2k:");

/// Value of a file of wxFileConfig. The backslash is its escape character.
QByteArray value(QString text)
{
    text.remove(u'\n').remove(u'\r');
    return text.replace(u'\\', QLatin1String("\\\\")).toUtf8();
}

/// aMule stores each byte of a path as one character, whatever the encoding of the system.
QByteArray pathValue(const QString& path)
{
    return value(QString::fromLatin1(QFile::encodeName(path)));
}

/// Sleeps, unless the user cancels.
bool pauseFor(std::chrono::milliseconds duration, const std::stop_token& stop)
{
    const auto end = std::chrono::steady_clock::now() + duration;
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < end) {
        std::this_thread::sleep_for(std::min<std::chrono::milliseconds>(duration, std::chrono::milliseconds(50)));
    }
    return !stop.stop_requested();
}

} // namespace

Ed2kEngine::Ed2kEngine(std::unique_ptr<Ed2kBackend> backend, HttpClient& http, OptionsProvider options, ServerProvider servers, QString directory)
    : m_backend(std::move(backend)), m_http(http), m_options(std::move(options)), m_servers(std::move(servers)), m_directory(std::move(directory))
{
}

Ed2kEngine::~Ed2kEngine()
{
    close();
}

Status Ed2kEngine::writeConfiguration(const Ed2kOptions& options) const
{
    for (const QString& folder : {options.folder, options.incomplete, m_directory}) {
        if (!QDir().mkpath(folder)) {
            return fail(ErrorCode::Io, QStringLiteral("The folder %1 cannot be created").arg(folder));
        }
    }
    // The engine reads this name in its folder. It accepts the usual formats.
    const QString filter = m_directory + QStringLiteral("/ipfilter.dat");
    QFile::remove(filter);
    if (!options.ipFilter.isEmpty() && !QFile::copy(options.ipFilter, filter)) {
        qWarning("eD2k: the filter %s cannot be read", qPrintable(options.ipFilter));
    }
    QMap<QString, QMap<QString, QByteArray>> sections;
    for (const auto& [name, text] : options.native) {
        const auto slash = name.lastIndexOf(u'/');
        sections[slash < 0 ? QStringLiteral("eMule") : name.left(slash)][name.mid(slash + 1)] = value(text);
    }
    auto& main = sections[QStringLiteral("eMule")];
    main[QStringLiteral("Nick")] = value(options.nick.isEmpty() ? QStringLiteral("user") : options.nick);
    main[QStringLiteral("Port")] = QByteArray::number(options.port);
    main[QStringLiteral("UDPPort")] = QByteArray::number(options.udpPort);
    main[QStringLiteral("TempDir")] = pathValue(options.incomplete);
    main[QStringLiteral("IncomingDir")] = pathValue(options.folder);
    main[QStringLiteral("MaxDownload")] = QByteArray::number(options.maxDownload);
    main[QStringLiteral("MaxUpload")] = QByteArray::number(options.maxUpload);
    // connect() opens the networks, once the servers are known. They come from the chosen lists.
    for (const char* name : {"ConnectToKad", "ConnectToED2K", "Autoconnect", "Serverlist", "NewVersionCheck"}) {
        main[QLatin1String(name)] = "0";
    }
    main[QStringLiteral("FirstRunWizardDone")] = "1";
    sections[QStringLiteral("ExternalConnect")][QStringLiteral("AcceptExternalConnections")] = "0";
    sections[QStringLiteral("WebServer")][QStringLiteral("Enabled")] = "0";
    sections[QStringLiteral("MediaMetadata")][QStringLiteral("Enabled")] = "0";
    QByteArray content;
    for (auto section = sections.cbegin(); section != sections.cend(); ++section) {
        content += '[' + section.key().toLatin1() + "]\n";
        for (auto it = section->cbegin(); it != section->cend(); ++it) {
            content += it.key().toLatin1() + '=' + it.value() + '\n';
        }
    }
    return writeFile(m_directory + QStringLiteral("/amule.conf"), content);
}

bool Ed2kEngine::fetchContacts(const std::stop_token& stop) const
{
    const QString nodes = m_directory + QStringLiteral("/nodes.dat");
    if (QFileInfo(nodes).size() >= 100) {
        return false;
    }
    HttpRequest request;
    request.url = QUrl(QLatin1String(kNodes));
    const auto response = m_http.fetch(request, stop);
    const auto stored = response ? writeFile(nodes, response->body) : std::unexpected(response.error());
    if (!stored) { // The next connect() tries again.
        qWarning("Kad: %s", qPrintable(stored.error().message));
    }
    return bool(stored);
}

Status Ed2kEngine::start(const std::stop_token& stop)
{
    const Ed2kOptions options = m_options();
    if (!m_backend) {
        return fail(ErrorCode::Unavailable, QStringLiteral("This program was compiled without the eD2k engine"));
    }
    if (!options.enabled) {
        return fail(ErrorCode::Unavailable, QStringLiteral("Connect to the eD2k and Kad networks first, on the page Transfers"));
    }
    if (!options.allowed) {
        return fail(ErrorCode::Blocked, QStringLiteral("eD2k and Kad cannot be used while everything must go through Tor: they would show your address"));
    }
    if (m_closed) {
        return fail(ErrorCode::Cancelled, QStringLiteral("The program is closing"));
    }
    if (m_started) {
        return {};
    }
    if (const auto written = writeConfiguration(options); !written) {
        return written;
    }
    if (options.kad) {
        static_cast<void>(fetchContacts(stop));
    }
    if (const auto started = m_backend->start(m_directory); !started) {
        return started;
    }
    m_incoming = options.folder;
    m_started = true;
    return {};
}

Status Ed2kEngine::connect(std::stop_token stop)
{
    const QMutexLocker lock(&m_startMutex);
    if (const auto started = start(stop); !started) {
        return started;
    }
    const Ed2kOptions options = m_options();
    const Ed2kStatus now = m_backend->status();
    if (options.servers && now.servers == 0) {
        for (const auto& server : m_servers(stop)) {
            static_cast<void>(m_backend->addServer(server));
        }
    }
    m_backend->setLimits(options.maxDownload, options.maxUpload);
    // Kad can be enabled after the start of the engine, or its first download can fail. It only
    // reads its contacts when it starts.
    const bool contacts = options.kad && !now.kadConnected && fetchContacts(stop);
    if (contacts && now.kadRunning) {
        m_backend->setNetworks(options.servers, false);
    }
    const bool ready = !contacts && (!options.servers || now.connected || now.connecting) && (!options.kad || now.kadRunning);
    if (!ready) {
        m_backend->setNetworks(options.servers, options.kad);
    }
    return {};
}

void Ed2kEngine::disconnect()
{
    const QMutexLocker lock(&m_startMutex);
    if (m_started) {
        m_backend->setNetworks(false, false);
    }
}

void Ed2kEngine::setSpeeds(qint64 download, qint64 upload)
{
    if (!m_startMutex.tryLock()) {
        return;
    }
    const std::unique_lock lock(m_startMutex, std::adopt_lock);
    if (m_started && !m_closed) {
        const Ed2kOptions options = m_options();
        // At least 1: the engine takes 0 for the absence of a limit.
        const auto unit = [](qint64 bytes) { return bytes <= 0 ? 0 : std::max<qint64>(1, bytes / 1024); };
        m_backend->setLimits(int(strictest(unit(download), options.maxDownload)), int(strictest(unit(upload), options.maxUpload)));
    }
}

void Ed2kEngine::applyOptions()
{
    // connect() can hold the mutex for a long time, and reads the options at its end.
    if (!m_startMutex.tryLock()) {
        return;
    }
    const std::unique_lock lock(m_startMutex, std::adopt_lock);
    if (!m_started || m_closed) {
        return;
    }
    const Ed2kOptions options = m_options();
    const bool open = options.enabled && options.allowed;
    m_backend->setLimits(options.maxDownload, options.maxUpload);
    m_backend->setNetworks(open && options.servers, open && options.kad);
}

Ed2kStatus Ed2kEngine::status()
{
    return m_started && !m_closed ? m_backend->status() : Ed2kStatus{};
}

Result<int> Ed2kEngine::addServers(const QList<Ed2kServer>& servers)
{
    if (const auto ready = connect(); !ready) {
        return std::unexpected(ready.error());
    }
    const auto added = int(std::ranges::count_if(servers, [this](const auto& server) { return m_backend->addServer(server); }));
    if (const auto now = m_backend->status(); !now.connected && !now.connecting) {
        applyOptions();
    }
    return added;
}

Status Ed2kEngine::resumeSession()
{
    const Ed2kOptions options = m_options();
    return m_backend && options.enabled && options.allowed ? connect() : Status{};
}

Result<QList<SearchResult>> Ed2kEngine::search(const SearchQuery& query, std::chrono::seconds timeout, std::stop_token stop)
{
    if (const auto ready = connect(stop); !ready) {
        return std::unexpected(ready.error());
    }
    const auto limit = std::chrono::steady_clock::now() + timeout;
    const QMutexLocker lock(&m_searchMutex);
    // The first connection takes a few seconds. One of the wanted networks is enough.
    const bool kad = query.network != QLatin1String("local") && query.network != QLatin1String("global");
    const bool servers = query.network != QLatin1String("kad");
    const auto connection = std::min(limit, std::chrono::steady_clock::now() + kConnectionLimit);
    for (;;) {
        const Ed2kStatus now = m_backend->status();
        if ((kad && now.kadConnected) || (servers && now.connected)) {
            break;
        }
        if (std::chrono::steady_clock::now() >= connection || !pauseFor(std::max(m_interval, std::chrono::milliseconds(1)), stop)) {
            return fail(stop.stop_requested() ? ErrorCode::Cancelled : ErrorCode::Unavailable,
                        QStringLiteral("The program is not connected to this network yet"));
        }
    }
    const auto id = m_backend->search(query);
    if (!id) {
        return std::unexpected(id.error());
    }
    Ed2kBackend::Answer answer;
    int more = query.more;
    do {
        static_cast<void>(pauseFor(m_interval, stop));
        answer = m_backend->results(*id);
        if (!answer.results.isEmpty() && more > 0) {
            --more;
            m_backend->more(*id);
        }
    } while (answer.running && !stop.stop_requested() && std::chrono::steady_clock::now() < limit);
    m_backend->closeSearch(*id);

    QList<SearchResult> results;
    QSet<QString> known;
    for (auto& result : answer.results) {
        result.url = ed2kLink(result.hash, result.title, result.size);
        const QString extension = result.title.section(u'.', -1).toLower();
        result.category = categoryOfExtension(extension);
        if (result.category) {
            result.formats = {extension};
        }
        if (result.url.isValid() && !known.contains(result.hash)) {
            known.insert(result.hash);
            results.append(std::move(result));
        }
    }
    std::ranges::stable_sort(results, std::greater(), &SearchResult::seeders);
    for (int i = 0; i < results.size(); ++i) {
        results[i].position = i;
    }
    return results;
}

Status Ed2kEngine::add(const QUrl& link, const QString&)
{
    if (link.scheme() != QLatin1String("ed2k") || !link.path().startsWith(QLatin1String("|file|"))) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("Invalid eD2k link"));
    }
    if (const auto ready = connect(); !ready) {
        return ready;
    }
    return m_backend->addLink(linkText(link)) ? Status{}
                                              : fail(ErrorCode::InvalidArgument, QStringLiteral("This file is already in the list or on the disk"));
}

QList<Transfer> Ed2kEngine::transfers()
{
    if (!m_started || m_closed) {
        return {};
    }
    auto list = m_backend->transfers();
    for (auto& transfer : list) {
        transfer.id.prepend(kPrefix);
        if (transfer.isComplete()) {
            transfer.path = QDir(m_incoming).filePath(transfer.name);
        }
    }
    return list;
}

Status Ed2kEngine::onTransfer(const QString& id, bool (Ed2kBackend::*action)(const QString&))
{
    const bool done = m_started && !m_closed && (m_backend.get()->*action)(id.mid(kPrefix.size()));
    return done ? Status{} : fail(ErrorCode::NotFound, QStringLiteral("This download does not exist"));
}

Status Ed2kEngine::pause(const QString& id)
{
    return onTransfer(id, &Ed2kBackend::pause);
}

Status Ed2kEngine::resume(const QString& id)
{
    return onTransfer(id, &Ed2kBackend::resume);
}

Status Ed2kEngine::remove(const QString& id)
{
    return onTransfer(id, &Ed2kBackend::remove);
}

void Ed2kEngine::close()
{
    const QMutexLocker lock(&m_startMutex);
    if (m_started && !m_closed) {
        m_backend->stop();
    }
    m_closed = true;
}

} // namespace mse
