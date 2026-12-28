#include "core/Provider.h"

#include "core/Capsule.h"
#include "core/Hyphanet.h"

#include "core/AgentProvider.h"

#include "core/Ed2kEngine.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUrlQuery>
#include <QXmlStreamReader>

#include <algorithm>

#include <thread>

namespace mse {
namespace {

constexpr qsizetype kMaxItems = 20000; ///< Bound for the feeds that contain a whole catalog.

QString text(const QJsonValue& value, const QString& separator = QStringLiteral(", "))
{
    if (value.isArray()) {
        if (const auto runs = value.toArray(); runs.first().toObject().contains(QLatin1String("text"))) {
            QString whole;
            for (const auto& run : runs) {
                whole += run.toObject()[QLatin1String("text")].toString();
            }
            return whole;
        }
        QStringList parts;
        for (const auto& item : value.toArray()) {
            if (const QString part = text(item, separator); !part.isEmpty() && parts.size() < 5) {
                parts.append(part);
            }
        }
        return parts.join(separator);
    }
    if (value.isObject()) { // A formatted text, cut in parts.
        return value[QLatin1String("text")].toString();
    }
    if (value.isDouble()) {
        return QString::number(value.toDouble(), 'f', QLocale::FloatingPointShortest);
    }
    return value.toString();
}

QDateTime parseDate(const QString& value)
{
    if (value.size() == 4) {
        if (const int year = value.toInt(); year > 0) {
            return QDate(year, 1, 1).startOfDay(Qt::UTC);
        }
    }
    QDateTime date = QDateTime::fromString(value, Qt::ISODate);
    if (!date.isValid()) {
        date = QDateTime::fromString(value, Qt::RFC2822Date);
    }
    if (!date.isValid()) {
        date = QDate::fromString(value.left(10), Qt::ISODate).startOfDay(Qt::UTC);
    }
    if (bool number = false; !date.isValid() && value.size() >= 9) {
        const qint64 seconds = value.toLongLong(&number);
        date = number ? QDateTime::fromSecsSinceEpoch(seconds, Qt::UTC) : date;
    }
    return date;
}

/// Expands "https://host/{path}" with the values of an item. A mapping without braces is a path.
QString mapped(const QJsonValue& item, const QString& pattern)
{
    if (!pattern.contains(u'{')) {
        return pattern.isEmpty() ? QString() : text(jsonAt(item, pattern));
    }
    static const QRegularExpression placeholder(QStringLiteral("\\{([A-Za-z0-9_.-]+)\\}"));
    QString result;
    qsizetype last = 0;
    for (auto it = placeholder.globalMatch(pattern); it.hasNext();) {
        const auto match = it.next();
        const QString value = text(jsonAt(item, match.captured(1)));
        if (value.isEmpty()) {
            return {}; // An incomplete address would lead to a wrong page.
        }
        result += QStringView(pattern).mid(last, match.capturedStart() - last);
        result += QString::fromLatin1(QUrl::toPercentEncoding(value, "/"));
        last = match.capturedEnd();
    }
    return result + pattern.mid(last);
}

bool containsWords(const SearchResult& result, const QString& query)
{
    const QString content = result.title + u' ' + result.summary;
    return std::ranges::all_of(query.split(u' ', Qt::SkipEmptyParts), [&content](const QString& word) {
        return content.contains(word, Qt::CaseInsensitive);
    });
}

QString formatOfMime(const QString& type)
{
    static const QMap<QString, QString> table{
        {QStringLiteral("application/epub+zip"), QStringLiteral("epub")},
        {QStringLiteral("application/pdf"), QStringLiteral("pdf")},
        {QStringLiteral("application/x-mobipocket-ebook"), QStringLiteral("mobi")},
        {QStringLiteral("text/html"), QStringLiteral("html")},
        {QStringLiteral("text/plain"), QStringLiteral("txt")},
        {QStringLiteral("audio/mpeg"), QStringLiteral("mp3")},
        {QStringLiteral("video/mp4"), QStringLiteral("mp4")}};
    return table.value(type.section(u';', 0, 0).trimmed());
}

/// Extension for the many ways to name a format: "Text PDF", "VBR MP3", "audio/mpeg"...
/// Empty when it is not a file format known by the program.
QString formatOfName(const QString& name)
{
    static const QMap<QString, QString> table{{QStringLiteral("mpeg4"), QStringLiteral("mp4")},
                                              {QStringLiteral("matroska"), QStringLiteral("mkv")},
                                              {QStringLiteral("vorbis"), QStringLiteral("ogg")},
                                              {QStringLiteral("mp31"), QStringLiteral("mp3")},
                                              {QStringLiteral("mp32"), QStringLiteral("mp3")}};
    const QString lower = name.toLower();
    if (const QString format = formatOfMime(lower); !format.isEmpty()) {
        return format;
    }
    const QString word = lower.section(u' ', -1).section(u'/', -1);
    const QString format = table.value(word, word);
    return categoryOfExtension(format) ? format : QString();
}

QString capture(const QString& pattern, const QString& content)
{
    if (pattern.isEmpty()) {
        return {};
    }
    const QRegularExpression expression(pattern, QRegularExpression::DotMatchesEverythingOption |
                                                     QRegularExpression::CaseInsensitiveOption);
    return expression.match(content).captured(1);
}

/// Marks the address of a torrent file, which does not always end with ".torrent".
QUrl torrentFile(QUrl url)
{
    if (url.scheme() != QLatin1String("magnet")) {
        url.setFragment(QStringLiteral("torrent"));
    }
    return url;
}

/// Reads a page without any rule: a result is a row whose link contains every word.
QList<SearchResult> readRows(const QString& html, const QString& words)
{
    constexpr auto options = QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption;
    static const QRegularExpression rows[]{QRegularExpression(QStringLiteral("<tr\\b(?:(?!<tr\\b).)*?</tr>"), options),
                                           QRegularExpression(QStringLiteral("<(li|article)\\b(?:(?!<\\1\\b).)*?</\\1>"), options)};
    static const QRegularExpression link(QStringLiteral("<a\\s[^>]*?href\\s*=\\s*(?|\"([^\"]*)\"|'([^']*)')[^>]*>(.*?)</a>"), options);
    static const QRegularExpression size(QStringLiteral("(\\d+(?:[.,]\\d+)?\\s*[KMGT](?:i?B|o))\\b"), options);
    static const QRegularExpression seeders(QStringLiteral("class\\s*=\\s*[\"'][^\"']*seed[^\"']*[\"'][^>]*>(?:\\s*<[^>]*>)*\\s*(\\d+)"), options);
    static const QRegularExpression download(QStringLiteral("\\.torrent$|(?:^|[/_-])(?:download|dl|telecharger)(?:[/._-]|$)"), options);
    QList<SearchResult> results;
    for (const auto& row : rows) {
        for (auto it = row.globalMatch(html); it.hasNext() && results.size() < kMaxItems;) {
            const QString block = it.next().captured();
            SearchResult result;
            QUrl file;
            for (auto links = link.globalMatch(block); links.hasNext();) {
                const auto match = links.next();
                const QUrl url(plainText(match.captured(1)));
                SearchResult candidate;
                candidate.title = plainText(match.captured(2));
                if (url.scheme() == QLatin1String("magnet")) {
                    file = url;
                } else if (download.match(url.path()).hasMatch()) {
                    file = file.isEmpty() ? torrentFile(url) : file;
                } else if (candidate.title.size() > result.title.size() && containsWords(candidate, words)) {
                    result.title = candidate.title;
                    result.url = url;
                }
            }
            if (result.title.isEmpty()) {
                continue;
            }
            if (file.scheme() == QLatin1String("magnet")) {
                result.url = file;
            } else {
                result.file = file;
            }
            const QString text = plainText(block).remove(result.title);
            result.size = parseSize(size.match(text).captured(1));
            if (const auto match = seeders.match(block); match.hasMatch()) {
                result.seeders = match.captured(1).toInt();
            }
            results.append(std::move(result));
        }
        if (!results.isEmpty()) {
            break;
        }
    }
    return results;
}

/// Search on eD2k or Kad.
class Ed2kProvider final : public SearchProvider
{
public:
    explicit Ed2kProvider(Ed2kEngine& engine) : m_engine(engine) {}

    Result<QList<SearchResult>> search(const SearchContext& context) override
    {
        auto results = m_engine.search(context.query, std::chrono::seconds(context.source.timeout), context.stop);
        if (results) {
            for (auto& result : *results) {
                result.sourceId = context.source.id;
                result.sourceName = context.source.name;
            }
        }
        return results;
    }

private:
    Ed2kEngine& m_engine;
};

} // namespace

QString plainText(const QString& html)
{
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    static const QRegularExpression entity(QStringLiteral("&(#x[0-9a-fA-F]{1,6}|#[0-9]{1,7}|[a-zA-Z]{2,8});"));
    static const QMap<QString, QString> names{
        {QStringLiteral("amp"), QStringLiteral("&")},   {QStringLiteral("lt"), QStringLiteral("<")},
        {QStringLiteral("gt"), QStringLiteral(">")},    {QStringLiteral("quot"), QStringLiteral("\"")},
        {QStringLiteral("apos"), QStringLiteral("'")},  {QStringLiteral("nbsp"), QStringLiteral(" ")},
        {QStringLiteral("hellip"), QStringLiteral("…")}, {QStringLiteral("ndash"), QStringLiteral("–")},
        {QStringLiteral("mdash"), QStringLiteral("—")}, {QStringLiteral("rsquo"), QStringLiteral("’")}};
    QString content = html;
    content.replace(tags, QStringLiteral(" "));
    QString result;
    qsizetype last = 0;
    for (auto it = entity.globalMatch(content); it.hasNext();) {
        const auto match = it.next();
        const QString name = match.captured(1);
        QString value = names.value(name);
        if (name.startsWith(u'#')) {
            const bool hex = name.at(1) == u'x';
            const char32_t code = name.mid(hex ? 2 : 1).toUInt(nullptr, hex ? 16 : 10);
            const bool valid = code >= 0x20 && code <= 0x10FFFF && (code < 0xD800 || code > 0xDFFF);
            value = valid ? QString::fromUcs4(&code, 1) : QString();
        } else if (value.isEmpty()) {
            value = match.captured(0);
        }
        result += QStringView(content).mid(last, match.capturedStart() - last);
        result += value;
        last = match.capturedEnd();
    }
    return (result + content.mid(last)).simplified();
}

QJsonValue jsonAt(const QJsonValue& root, const QString& path)
{
    QJsonValue value = root;
    for (const auto& key : path.split(u'.', Qt::SkipEmptyParts)) {
        bool number = false;
        const int index = key.toInt(&number);
        value = value.isArray() && number ? value.toArray().at(index) : value.toObject().value(key);
    }
    return value;
}

QUrl buildUrl(const Source& source, const SearchQuery& query, const Credentials& credentials)
{
    const auto values = source.options[QStringLiteral("categoryValues")].toObject();
    QStringList selected;
    for (const auto category : allCategories()) {
        if (query.categories.testFlag(category) && values.contains(categoryId(category))) {
            selected.append(values[categoryId(category)].toString());
        }
    }
    const QString category = selected.isEmpty()
                                 ? source.options[QStringLiteral("categoryDefault")].toString()
                                 : selected.join(source.options[QStringLiteral("categoryJoin")].toString(QStringLiteral(",")));
    const QString language = query.language.isEmpty()
                                 ? source.options[QStringLiteral("languageDefault")].toString()
                                 : query.language;
    const QMap<QString, QString> replacements{{QStringLiteral("query"), query.text},
                                              {QStringLiteral("limit"), QString::number(query.limit)},
                                              {QStringLiteral("language"), language},
                                              {QStringLiteral("category"), category},
                                              {QStringLiteral("safesearch"), QString::number(query.safeSearch)},
                                              {QStringLiteral("key"), credentials.password}};
    // One pass: a value that contains "{key}" must not be expanded again.
    static const QRegularExpression placeholder(QStringLiteral("\\{(query|limit|language|category|safesearch|key)\\}"));
    QByteArray encoded;
    qsizetype last = 0;
    for (auto it = placeholder.globalMatch(source.url); it.hasNext();) {
        const auto match = it.next();
        encoded += source.url.mid(last, match.capturedStart() - last).toUtf8();
        encoded += QUrl::toPercentEncoding(replacements.value(match.captured(1)));
        last = match.capturedEnd();
    }
    return QUrl::fromEncoded(encoded + source.url.mid(last).toUtf8());
}

bool completeResult(const SearchContext& context, const QUrl& base, SearchResult& result)
{
    static const QStringList schemes{QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("magnet"),
                                     QStringLiteral("gemini"), QStringLiteral("gopher"), QStringLiteral("hyphanet")};
    result.title = plainText(result.title).left(500);
    result.summary = plainText(result.summary).left(600);
    if (result.url.isEmpty() && !result.hash.isEmpty()) {
        result.url = magnetLink(result.hash, result.title);
    }
    if (result.url.isEmpty()) { // Resolved, it would become the address of the request.
        return false;
    }
    if (result.url.isRelative()) {
        result.url = base.resolved(result.url);
    }
    if (result.title.isEmpty() || !result.url.isValid() || !schemes.contains(result.url.scheme())) {
        return false;
    }
    if (!result.file.isEmpty()) {
        result.file = base.resolved(result.file);
        if (!result.file.isValid() || !result.file.scheme().startsWith(QLatin1String("http"))) {
            result.file.clear();
        }
    }
    result.sourceId = context.source.id;
    result.sourceName = context.source.name;
    result.site = context.source.host();
    result.formats.removeDuplicates();
    if (!result.category) {
        const auto& categories = context.source.categories;
        for (const auto category : allCategories()) {
            if (categories == Categories(category)) { // The source has a single category.
                result.category = category;
            }
        }
        for (const auto& format : result.formats) {
            result.category = result.category ? result.category : categoryOfExtension(format);
        }
    }
    return true;
}

std::unique_ptr<SearchProvider> DefaultProviderFactory::create(SourceKind kind)
{
    switch (kind) {
    case SourceKind::Json: return std::make_unique<JsonProvider>(m_http);
    case SourceKind::Feed: return std::make_unique<FeedProvider>(m_http);
    case SourceKind::Html: return std::make_unique<HtmlProvider>(m_http);
    case SourceKind::Link: return std::make_unique<LinkProvider>();
    case SourceKind::Ed2k: return std::make_unique<Ed2kProvider>(m_ed2k);
    case SourceKind::Capsule: return m_capsules ? std::make_unique<CapsuleProvider>(*m_capsules) : nullptr;
    case SourceKind::Hyphanet: return m_hyphanet ? std::make_unique<HyphanetProvider>(*m_hyphanet) : nullptr;
    case SourceKind::Agent: return m_agents ? std::make_unique<AgentProvider>(m_http, *m_agents) : nullptr;
    }
    return nullptr;
}

/// A site that is briefly overloaded says when to come back. Returns false when that is too
/// long for a search, or after a cancellation.
static bool waitBeforeRetry(const HttpResponse& response, const std::stop_token& stop)
{
    bool number = false;
    const int seconds = response.headers.value("retry-after", "2").toInt(&number);
    if (!number || seconds < 0 || seconds > 5) {
        return false;
    }
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (std::chrono::steady_clock::now() < end && !stop.stop_requested()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return !stop.stop_requested();
}

Result<QList<SearchResult>> WebProvider::search(const SearchContext& context)
{
    const Source& source = context.source;
    if (!source.auth.isEmpty() && context.credentials.isEmpty()) {
        return fail(ErrorCode::Auth, QStringLiteral("%1 needs credentials").arg(source.name));
    }
    HttpRequest request;
    request.url = buildUrl(source, context.query, context.credentials);
    request.timeout = std::chrono::seconds(source.timeout);
    request.viaTor = source.isOnion();
    request.allowPrivate = source.isLocal();
    request.cacheFor = std::chrono::minutes(source.options[QStringLiteral("cacheMinutes")].toInt());
    if (source.auth == QLatin1String("basic")) {
        request.user = context.credentials.user;
        request.password = context.credentials.password;
    } else if (source.auth == QLatin1String("bearer")) {
        request.headers["Authorization"] = "Bearer " + context.credentials.password.toUtf8();
    }
    const bool withForm = source.auth == QLatin1String("form");
    if (withForm) {
        if (const auto signedIn = m_http.signIn(source, context.credentials, context.stop); !signedIn) {
            return std::unexpected(signedIn.error());
        }
    } else if (source.isLocal() || source.auth == QLatin1String("basic") || source.auth == QLatin1String("bearer")) {
        const QByteArray account = (request.user + u':' + request.password).toUtf8().toBase64();
        m_http.remember(source, request.user.isEmpty() ? request.headers.value("Authorization") : "Basic " + account);
    }
    if (const auto ready = prepare(context, request); !ready) {
        return std::unexpected(ready.error());
    }
    auto response = m_http.send(request, context.stop);
    if (response && (response->status == 429 || response->status == 503) && waitBeforeRetry(*response, context.stop)) {
        response = m_http.send(request, context.stop);
    }
    if (withForm && response && SiteSessions::isSignedOut(*response)) { // The session ended.
        if (const auto signedIn = m_http.signIn(source, context.credentials, context.stop, true); !signedIn) {
            return std::unexpected(signedIn.error());
        }
        response = m_http.send(request, context.stop);
    }
    // Some interfaces answer "404" when nothing matches, which is not a failure.
    if (const int empty = source.options[QStringLiteral("emptyStatus")].toInt(); response && empty > 0 && response->status == empty) {
        return QList<SearchResult>();
    }
    if (const auto accepted = checkStatus(response, request); !accepted) {
        return std::unexpected(accepted.error());
    }
    auto results = parse(context, *response);
    if (!results) {
        return results;
    }
    const bool filter = source.options[QStringLiteral("filterLocally")].toBool();
    // Some pages declare another base for their relative links.
    const QUrl base = response->url.resolved(QUrl(source.options[QStringLiteral("baseUrl")].toString()));
    QList<SearchResult> accepted;
    for (auto& result : *results) {
        if (accepted.size() < context.query.limit && completeResult(context, base, result) &&
            (!filter || containsWords(result, context.query.text))) {
            result.position = int(accepted.size());
            accepted.append(std::move(result));
        }
    }
    return accepted;
}

Status WebProvider::prepare(const SearchContext&, HttpRequest&)
{
    return {};
}

/// Replaces the placeholders in the texts of a JSON body. A text such as "{limit}" stays a text.
static QJsonValue filled(const QJsonValue& value, const SearchQuery& query)
{
    if (value.isObject()) {
        QJsonObject object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) {
            *it = filled(*it, query);
        }
        return object;
    }
    if (value.isArray()) {
        QJsonArray list;
        for (const auto& item : value.toArray()) {
            list.append(filled(item, query));
        }
        return list;
    }
    const QString text = value.toString();
    return text == QLatin1String("{query}") ? QJsonValue(query.text) : text == QLatin1String("{language}") ? QJsonValue(query.language.isEmpty() ? QStringLiteral("en") : query.language)
           : text == QLatin1String("{limit}") ? QJsonValue(query.limit) : value;
}

/// Every object with this name, wherever it is.
static void collect(const QJsonValue& value, const QString& name, QJsonArray& found, int depth = 0)
{
    if (depth > 40 || found.size() >= kMaxItems) {
        return;
    }
    if (value.isArray()) {
        for (const auto& item : value.toArray()) {
            collect(item, name, found, depth + 1);
        }
        return;
    }
    const QJsonObject object = value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
        it.key() == name ? found.append(*it) : collect(*it, name, found, depth + 1);
    }
}

Status JsonProvider::prepare(const SearchContext& context, HttpRequest& request)
{
    if (const auto body = context.source.options[QStringLiteral("body")]; body.isObject()) {
        request.method = "POST";
        request.headers["Content-Type"] = "application/json";
        request.body = QJsonDocument(filled(body, context.query).toObject()).toJson(QJsonDocument::Compact);
    }
    return {};
}

Result<QList<SearchResult>> JsonProvider::parse(const SearchContext& context, const HttpResponse& response) const
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(response.body, &error);
    if (error.error != QJsonParseError::NoError) {
        return fail(ErrorCode::Format, QStringLiteral("%1 did not return JSON data").arg(context.source.name));
    }
    const QJsonValue root = document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object());
    const auto& options = context.source.options;
    if (const auto problem = jsonAt(root, options[QStringLiteral("error")].toString(QStringLiteral("error.info")));
        problem.isString()) {
        return fail(ErrorCode::Network, QStringLiteral("%1: %2").arg(context.source.name, plainText(problem.toString())));
    }
    const QJsonValue items = jsonAt(root, options[QStringLiteral("items")].toString());
    QJsonArray list = items.toArray();
    if (items.isObject()) { // MediaWiki indexes the pages by identifier.
        for (const auto& item : items.toObject()) {
            list.append(item);
        }
    }
    if (const QString name = options[QStringLiteral("itemsNamed")].toString(); !name.isEmpty()) {
        list = {};
        collect(items, name, list);
    }
    const auto fields = options[QStringLiteral("fields")].toObject();
    const auto categories = options[QStringLiteral("categoryMap")].toObject();
    const auto field = [&fields](const char* name) { return fields[QLatin1String(name)].toString(); };
    QList<SearchResult> results;
    for (const auto& item : list) {
        SearchResult result;
        result.title = mapped(item, field("title"));
        result.url = QUrl(mapped(item, field("url")));
        result.file = QUrl(mapped(item, field("file")));
        result.summary = mapped(item, field("summary"));
        result.author = plainText(mapped(item, field("author")));
        result.language = mapped(item, field("language"));
        result.date = parseDate(mapped(item, field("date")));
        result.hash = mapped(item, field("hash")).toLower();
        if (const QString size = mapped(item, field("size")); !size.isEmpty()) {
            result.size = parseSize(size);
        }
        if (const QString seeders = mapped(item, field("seeders")); !seeders.isEmpty()) {
            result.seeders = seeders.toInt();
        }
        const auto formats = jsonAt(item, field("formats"));
        for (const auto& format : formats.isString() ? QJsonArray{formats} : formats.toArray()) {
            if (const QString name = formatOfName(format.toString()); !name.isEmpty()) {
                result.formats.append(name);
            }
        }
        result.category = categoryFromId(categories[mapped(item, field("category"))].toString());
        results.append(std::move(result));
    }
    return results;
}

Result<QList<SearchResult>> FeedProvider::parse(const SearchContext& context, const HttpResponse& response) const
{
    const auto& options = context.source.options;
    const QRegularExpression linkFilter(options[QStringLiteral("linkFilter")].toString());
    const QRegularExpression linkPattern(options[QStringLiteral("linkPattern")].toString());
    QXmlStreamReader xml(response.body);
    QList<SearchResult> results;
    SearchResult current;
    QString link;
    bool inItem = false;
    while (!xml.atEnd() && results.size() < kMaxItems) {
        const auto token = xml.readNext();
        const QString name = xml.name().toString();
        if (token == QXmlStreamReader::EndElement && inItem &&
            (name == QLatin1String("item") || name == QLatin1String("entry"))) {
            inItem = false;
            if (linkFilter.pattern().isEmpty() || linkFilter.match(link).hasMatch()) {
                if (!linkPattern.pattern().isEmpty()) {
                    link.replace(linkPattern, options[QStringLiteral("linkReplacement")].toString());
                }
                current.url = QUrl(link);
                results.append(std::move(current));
            }
            continue;
        }
        if (token != QXmlStreamReader::StartElement) {
            continue;
        }
        if (name == QLatin1String("error") && !inItem) { // Torznab reports the errors this way.
            return fail(ErrorCode::Network, QStringLiteral("%1: %2").arg(context.source.name,
                            xml.attributes().value(QStringLiteral("description")).toString()));
        }
        if (name == QLatin1String("item") || name == QLatin1String("entry")) {
            inItem = true;
            current = {};
            link.clear();
            continue;
        }
        if (!inItem) {
            continue;
        }
        const auto attributes = xml.attributes();
        const auto content = [&xml] {
            return xml.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
        };
        if (name == QLatin1String("title")) {
            current.title = content();
        } else if (name == QLatin1String("link")) {
            const QString href = attributes.value(QStringLiteral("href")).toString();
            const QString relation = attributes.value(QStringLiteral("rel")).toString();
            const QString format = formatOfMime(attributes.value(QStringLiteral("type")).toString());
            if (href.isEmpty()) {
                link = content();
            } else if (relation.contains(QLatin1String("acquisition")) || relation == QLatin1String("enclosure")) {
                if (current.file.isEmpty() && !format.isEmpty()) {
                    current.file = response.url.resolved(QUrl(href));
                }
                current.formats.append(format.isEmpty() ? QStringList{} : QStringList{format});
                link = link.isEmpty() ? href : link;
            } else if (relation.isEmpty() || relation == QLatin1String("alternate") ||
                       (relation == QLatin1String("subsection") && link.isEmpty())) {
                link = href;
            }
        } else if (name == QLatin1String("enclosure")) {
            const QString type = attributes.value(QStringLiteral("type")).toString();
            if (const QString format = formatOfMime(type); !format.isEmpty()) {
                current.formats.append(format);
            }
            const qint64 length = attributes.value(QStringLiteral("length")).toLongLong();
            current.size = length > 0 ? length : current.size;
            current.file = QUrl(attributes.value(QStringLiteral("url")).toString());
            if (type == QLatin1String("application/x-bittorrent")) {
                current.file = torrentFile(current.file);
            }
            link = link.isEmpty() ? attributes.value(QStringLiteral("url")).toString() : link;
        } else if (name == QLatin1String("attr")) { // torznab:attr
            const auto key = attributes.value(QStringLiteral("name"));
            const QString value = attributes.value(QStringLiteral("value")).toString();
            if (key == QLatin1String("seeders")) {
                current.seeders = value.toInt();
            } else if (key == QLatin1String("size")) {
                current.size = value.toLongLong();
            } else if (key == QLatin1String("infohash")) {
                current.hash = value.toLower();
            }
        } else if (name == QLatin1String("infohash")) {
            current.hash = content().toLower();
        } else if (name == QLatin1String("size")) {
            current.size = parseSize(content());
        } else if (name == QLatin1String("description") || name == QLatin1String("summary") ||
                   name == QLatin1String("content")) {
            const QString summary = content().left(4000);
            current.summary = current.summary.isEmpty() ? summary : current.summary;
        } else if (name == QLatin1String("name") || name == QLatin1String("creator")) {
            const QString author = content();
            current.author += current.author.isEmpty() ? author : QStringLiteral(", ") + author;
        } else if (name == QLatin1String("pubDate") || name == QLatin1String("published") ||
                   name == QLatin1String("issued")) {
            current.date = parseDate(content());
        } else if (name == QLatin1String("language")) {
            current.language = content();
        }
    }
    if (xml.hasError()) {
        return fail(ErrorCode::Format, QStringLiteral("%1 returned an invalid feed").arg(context.source.name));
    }
    return results;
}

Status HtmlProvider::prepare(const SearchContext& context, HttpRequest& request)
{
    const QString address = context.source.options[QStringLiteral("formUrl")].toString();
    if (address.isEmpty()) {
        return {};
    }
    HttpRequest form = request;
    form.url = QUrl(address);
    if (form.url.host() != request.url.host()) {
        return fail(ErrorCode::Blocked, QStringLiteral("The form of %1 is on another server").arg(context.source.name));
    }
    const auto response = m_http.fetch(form, context.stop);
    if (!response) {
        return std::unexpected(response.error());
    }
    static const QRegularExpression input(QStringLiteral("<input[^>]*type=\"hidden\"[^>]*>"));
    const QString html = QString::fromUtf8(response->body);
    QUrlQuery query(request.url);
    for (auto it = input.globalMatch(html); it.hasNext();) {
        const QString tag = it.next().captured();
        const QString name = capture(QStringLiteral("name=\"([^\"]*)\""), tag);
        if (!name.isEmpty() && !query.hasQueryItem(name)) {
            query.addQueryItem(name, plainText(capture(QStringLiteral("value=\"([^\"]*)\""), tag)));
        }
    }
    request.url.setQuery(query);
    return {};
}

Result<QList<SearchResult>> HtmlProvider::parse(const SearchContext& context, const HttpResponse& response) const
{
    const auto& options = context.source.options;
    const auto option = [&options](const char* name) { return options[QLatin1String(name)].toString(); };
    const QRegularExpression item(option("item"), QRegularExpression::DotMatchesEverythingOption |
                                                      QRegularExpression::CaseInsensitiveOption);
    if (option("item").isEmpty()) {
        return readRows(QString::fromUtf8(response.body), context.query.text);
    }
    if (!item.isValid()) {
        return fail(ErrorCode::Format, QStringLiteral("%1 has no usable pattern").arg(context.source.name));
    }
    const QString html = QString::fromUtf8(response.body);
    QList<SearchResult> results;
    for (auto it = item.globalMatch(html); it.hasNext() && results.size() < kMaxItems;) {
        const QString block = it.next().captured();
        SearchResult result;
        result.title = capture(option("title"), block);
        result.summary = capture(option("summary"), block);
        QUrl url(plainText(capture(option("link"), block)));
        // Many engines link to a redirection that contains the real address.
        if (const QString parameter = option("linkParameter"); !parameter.isEmpty()) {
            if (const QString target = QUrlQuery(url).queryItemValue(parameter, QUrl::FullyDecoded); !target.isEmpty()) {
                url = QUrl(target);
            }
        }
        result.url = url;
        result.file = QUrl(plainText(capture(option("file"), block)));
        results.append(std::move(result));
    }
    return results;
}

Result<QList<SearchResult>> LinkProvider::search(const SearchContext& context)
{
    SearchResult result;
    result.title = context.source.name;
    result.url = buildUrl(context.source, context.query, context.credentials);
    result.summary = context.source.description;
    result.opensSearch = true;
    if (!completeResult(context, {}, result)) {
        return fail(ErrorCode::Format, QStringLiteral("%1 has an invalid address").arg(context.source.name));
    }
    return QList<SearchResult>{result};
}

} // namespace mse
