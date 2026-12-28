#include "core/Source.h"

#include "core/AddressPolicy.h"
#include "core/AgentClient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

namespace mse {
namespace {

constexpr int kFormat = 1;
constexpr qsizetype kMaxSources = 5000;

template <typename T> struct Named
{
    T value;
    const char* id;
};

constexpr Named<SourceGroup> kGroups[]{
    {SourceGroup::Web, "web"},         {SourceGroup::Media, "media"},
    {SourceGroup::Software, "software"}, {SourceGroup::Ebook, "ebook"},
    {SourceGroup::Abandonware, "abandonware"}, {SourceGroup::Torrent, "torrent"},
    {SourceGroup::Emule, "emule"},     {SourceGroup::Onion, "onion"},
    {SourceGroup::I2p, "i2p"},         {SourceGroup::Hyphanet, "hyphanet"},
    {SourceGroup::Capsule, "capsule"}, {SourceGroup::Ai, "ai"}};
constexpr Named<SourceKind> kKinds[]{
    {SourceKind::Json, "json"}, {SourceKind::Feed, "feed"},
    {SourceKind::Html, "html"}, {SourceKind::Link, "link"},
    {SourceKind::Ed2k, "ed2k"}, {SourceKind::Agent, "agent"},
    {SourceKind::Capsule, "capsule"}, {SourceKind::Hyphanet, "hyphanet"}};

template <typename T, size_t N> QString idOf(const Named<T> (&table)[N], T value)
{
    for (const auto& entry : table) {
        if (entry.value == value) {
            return QLatin1String(entry.id);
        }
    }
    return {};
}

template <typename T, size_t N> bool read(const Named<T> (&table)[N], const QString& id, T& value)
{
    for (const auto& entry : table) {
        if (id == QLatin1String(entry.id)) {
            value = entry.value;
            return true;
        }
    }
    return false;
}

QStringList strings(const QJsonValue& value)
{
    QStringList list;
    for (const auto& item : value.toArray()) {
        list.append(item.toString());
    }
    return list;
}

/// The placeholders are not valid in a host name, so they are replaced first.
QUrl concreteUrl(const QString& pattern)
{
    static const QRegularExpression placeholder(QStringLiteral("\\{[a-z]+\\}"));
    return QUrl(QString(pattern).replace(placeholder, QStringLiteral("x")));
}

bool usesNetworkAddress(SourceKind kind)
{
    return kind != SourceKind::Ed2k && kind != SourceKind::Hyphanet;
}

Result<Source> parseSource(const QJsonObject& object, SourceOrigin origin)
{
    Source source;
    source.id = object[QStringLiteral("id")].toString();
    source.name = object[QStringLiteral("name")].toString().trimmed();
    source.description = object[QStringLiteral("description")].toString();
    if (!read(kGroups, object[QStringLiteral("group")].toString(), source.group)) {
        return fail(ErrorCode::Format, QStringLiteral("unknown group"));
    }
    if (!read(kKinds, object[QStringLiteral("kind")].toString(), source.kind)) {
        return fail(ErrorCode::Format, QStringLiteral("unknown kind"));
    }
    if (const QString topic = object[QStringLiteral("topic")].toString(); allTopics().contains(topic)) {
        source.topic = topic; // A more recent catalog can contain others.
    }
    source.url = object[QStringLiteral("url")].toString();
    source.homepage = object[QStringLiteral("homepage")].toString();
    for (const auto& id : strings(object[QStringLiteral("categories")])) {
        const auto category = categoryFromId(id);
        if (!category) {
            return fail(ErrorCode::Format, QStringLiteral("unknown category %1").arg(id));
        }
        source.categories |= *category;
    }
    source.languages = strings(object[QStringLiteral("languages")]);
    source.rights = object[QStringLiteral("rights")].toString(QStringLiteral("unverified"));
    source.verified = QDate::fromString(object[QStringLiteral("verified")].toString(), Qt::ISODate);
    source.enabled = object[QStringLiteral("enabled")].toBool(true);
    source.priority = object[QStringLiteral("priority")].toInt(50);
    source.timeout = object[QStringLiteral("timeout")].toInt(15);
    source.auth = object[QStringLiteral("auth")].toString();
    source.options = object[QStringLiteral("options")].toObject();
    source.origin = origin;
    if (const auto valid = validateSource(source); !valid) {
        return std::unexpected(valid.error());
    }
    return source;
}

} // namespace

QString groupId(SourceGroup group)
{
    return idOf(kGroups, group);
}

const QList<SourceGroup>& allGroups()
{
    static const QList<SourceGroup> groups = [] {
        QList<SourceGroup> list;
        for (const auto& entry : kGroups) {
            list.append(entry.value);
        }
        return list;
    }();
    return groups;
}

QString kindId(SourceKind kind)
{
    return idOf(kKinds, kind);
}

const QStringList& allTopics()
{
    static const QStringList topics{
        QStringLiteral("general"), QStringLiteral("country"), QStringLiteral("kids"), QStringLiteral("ai"),
        QStringLiteral("reference"), QStringLiteral("dictionaries"), QStringLiteral("science"),
        QStringLiteral("medicine"), QStringLiteral("mathematics"), QStringLiteral("space"),
        QStringLiteral("nature"), QStringLiteral("engineering"), QStringLiteral("hardware"),
        QStringLiteral("patents"), QStringLiteral("law"), QStringLiteral("government"),
        QStringLiteral("statistics"), QStringLiteral("education"), QStringLiteral("books"),
        QStringLiteral("archives"), QStringLiteral("genealogy"), QStringLiteral("news"),
        QStringLiteral("factcheck"), QStringLiteral("images"), QStringLiteral("art"), QStringLiteral("video"),
        QStringLiteral("movies"), QStringLiteral("animation"), QStringLiteral("documentaries"),
        QStringLiteral("music"), QStringLiteral("podcasts"), QStringLiteral("games"), QStringLiteral("code"),
        QStringLiteral("software"), QStringLiteral("mobile"), QStringLiteral("security"),
        QStringLiteral("maps"), QStringLiteral("travel"), QStringLiteral("food"), QStringLiteral("jobs"),
        QStringLiteral("business"), QStringLiteral("finance"), QStringLiteral("shopping"),
        QStringLiteral("housing"), QStringLiteral("cars"), QStringLiteral("sports"), QStringLiteral("social")};
    return topics;
}

QString Source::host() const
{
    return usesNetworkAddress(kind) ? concreteUrl(url).host() : QString();
}

bool Source::isOnion() const
{
    return isOnionHost(host());
}

bool Source::isI2p() const
{
    return isI2pHost(host());
}

bool Source::accepts(const SearchQuery& query) const
{
    const bool category = !query.categories || !categories || (categories & query.categories);
    const bool language =
        query.language.isEmpty() || languages.isEmpty() || languages.contains(query.language);
    return category && language;
}

QJsonObject Source::toJson() const
{
    QJsonArray names;
    for (const auto category : allCategories()) {
        if (categories.testFlag(category)) {
            names.append(categoryId(category));
        }
    }
    QJsonObject object{{QStringLiteral("id"), id},
                       {QStringLiteral("name"), name},
                       {QStringLiteral("group"), groupId(group)},
                       {QStringLiteral("kind"), kindId(kind)},
                       {QStringLiteral("url"), url},
                       {QStringLiteral("rights"), rights},
                       {QStringLiteral("enabled"), enabled},
                       {QStringLiteral("priority"), priority},
                       {QStringLiteral("timeout"), timeout}};
    const auto add = [&object](const QString& key, const QJsonValue& value, bool present) {
        if (present) {
            object[key] = value;
        }
    };
    add(QStringLiteral("description"), description, !description.isEmpty());
    add(QStringLiteral("topic"), topic, !topic.isEmpty());
    add(QStringLiteral("homepage"), homepage, !homepage.isEmpty());
    add(QStringLiteral("categories"), names, !names.isEmpty());
    add(QStringLiteral("languages"), QJsonArray::fromStringList(languages), !languages.isEmpty());
    add(QStringLiteral("verified"), verified.toString(Qt::ISODate), verified.isValid());
    add(QStringLiteral("auth"), auth, !auth.isEmpty());
    add(QStringLiteral("options"), options, !options.isEmpty());
    return object;
}

Status validateSource(const Source& source)
{
    static const QRegularExpression idPattern(QStringLiteral("^[a-z0-9][a-z0-9._-]{0,79}$"));
    static const QStringList authentications{QString(), QStringLiteral("basic"), QStringLiteral("key"),
                                             QStringLiteral("bearer"), QStringLiteral("form")};
    const auto invalid = [](const QString& text) { return fail(ErrorCode::InvalidArgument, text); };
    if (!idPattern.match(source.id).hasMatch()) {
        return invalid(QStringLiteral("invalid identifier"));
    }
    if (source.name.isEmpty() || source.name.size() > 200) {
        return invalid(QStringLiteral("missing name"));
    }
    if (source.priority < 1 || source.priority > 100 || source.timeout < 1 || source.timeout > 180) {
        return invalid(QStringLiteral("priority or timeout out of range"));
    }
    if (!authentications.contains(source.auth)) {
        return invalid(QStringLiteral("unknown authentication"));
    }
    if (source.isLocal() && source.origin == SourceOrigin::Synchronized) {
        return invalid(QStringLiteral("a downloaded catalog cannot use the local network"));
    }
    if (source.kind == SourceKind::Hyphanet) {
        return isHyphanetKey(source.url) ? Status{} : invalid(QStringLiteral("a key such as USK@... is expected"));
    }
    if (!usesNetworkAddress(source.kind)) {
        return source.origin == SourceOrigin::Synchronized
                   ? invalid(QStringLiteral("a downloaded catalog cannot use a peer-to-peer network"))
                   : Status{};
    }
    if (source.kind == SourceKind::Agent) {
        if (source.origin == SourceOrigin::Synchronized) { // It would receive a key and paid questions.
            return invalid(QStringLiteral("a downloaded catalog cannot define an AI agent"));
        }
        if (!isAgentProtocol(source.options[QStringLiteral("protocol")].toString())) {
            return invalid(QStringLiteral("unknown protocol"));
        }
    }
    const QUrl url = concreteUrl(source.url);
    if (!url.isValid() || url.host().isEmpty()) {
        return invalid(QStringLiteral("invalid address"));
    }
    if (isOnionHost(url.host())) {
        if (!isValidOnionHost(url.host())) {
            return invalid(QStringLiteral("invalid onion address (wrong checksum)"));
        }
    } else if (source.kind == SourceKind::Capsule) {
        if (url.scheme() != QLatin1String("gemini") && url.scheme() != QLatin1String("gopher")) {
            return invalid(QStringLiteral("the address must use gemini or gopher"));
        }
    } else if (isI2pHost(url.host())) {
        if (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https")) {
            return invalid(QStringLiteral("invalid address"));
        }
    } else if (url.scheme() != QLatin1String("https") &&
               !(url.scheme() == QLatin1String("http") &&
                 (source.isLocal() || source.kind == SourceKind::Link))) {
        // A link is only opened by the browser. Everything else needs TLS.
        return invalid(QStringLiteral("the address must use https"));
    }
    // A placeholder in the host would let the text of the search choose the server.
    static const QRegularExpression authority(QStringLiteral("^[a-z]+://[^/?#]*[{}@]"));
    if (authority.match(source.url).hasMatch()) {
        return invalid(QStringLiteral("placeholders are not allowed in the host name"));
    }
    return {};
}

Result<QList<Source>> parseCatalog(const QByteArray& json, SourceOrigin origin, QStringList* warnings)
{
    QJsonParseError error;
    const auto root = QJsonDocument::fromJson(json, &error).object();
    if (error.error != QJsonParseError::NoError) {
        return fail(ErrorCode::Format, QStringLiteral("Invalid catalog: %1").arg(error.errorString()));
    }
    if (root[QStringLiteral("format")].toInt() != kFormat || !root[QStringLiteral("sources")].isArray()) {
        return fail(ErrorCode::Format, QStringLiteral("This file is not a supported catalog"));
    }
    const auto entries = root[QStringLiteral("sources")].toArray();
    if (entries.size() > kMaxSources) {
        return fail(ErrorCode::Format, QStringLiteral("The catalog contains too many sources"));
    }
    QList<Source> sources;
    QSet<QString> known;
    for (const auto& entry : entries) {
        auto source = parseSource(entry.toObject(), origin);
        if (source && known.contains(source->id)) {
            source = fail(ErrorCode::Format, QStringLiteral("duplicate identifier"));
        }
        if (source) {
            known.insert(source->id);
            sources.append(std::move(*source));
        } else if (warnings) {
            warnings->append(entry[QStringLiteral("id")].toString() + QStringLiteral(": ") +
                             source.error().message);
        }
    }
    return sources;
}

QByteArray writeCatalog(const QList<Source>& sources)
{
    QJsonArray entries;
    for (const auto& source : sources) {
        entries.append(source.toJson());
    }
    return QJsonDocument(QJsonObject{{QStringLiteral("format"), kFormat},
                                     {QStringLiteral("sources"), entries}}).toJson();
}

} // namespace mse
