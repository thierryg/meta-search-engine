#include "core/McpClient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

#include <algorithm>

namespace mse {
namespace {

constexpr char kModern[] = "2026-07-28";
constexpr char kLegacy[] = "2025-11-25";
constexpr qsizetype kMaxPages = 200;

QJsonObject identity()
{
    return {{QStringLiteral("name"), QStringLiteral("meta-search-engine")}, {QStringLiteral("version"), QStringLiteral(MSE_VERSION)}};
}

/// First non-empty text among several names of a member.
QString first(const QJsonObject& object, std::initializer_list<const char*> names)
{
    for (const char* name : names) {
        const auto value = object[QLatin1String(name)];
        if (const QString text = value.isArray() ? value.toArray().first().toString() : value.toString(); !text.trimmed().isEmpty()) {
            return text.trimmed();
        }
    }
    return {};
}

bool isWeb(const QUrl& url)
{
    return url.isValid() && !url.host().isEmpty() && (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http"));
}

void add(QList<Citation>& pages, Citation page)
{
    if (isWeb(page.url) && pages.size() < kMaxPages && std::ranges::find(pages, page.url, &Citation::url) == pages.end()) {
        page.title = page.title.isEmpty() ? page.url.host() + page.url.path() : page.title;
        pages.append(std::move(page));
    }
}

/// Every object with an address, whatever the structure of the server is.
void readJson(const QJsonValue& value, QList<Citation>& pages, int depth = 0)
{
    if (depth > 8) {
        return;
    }
    if (value.isArray()) {
        for (const auto& item : value.toArray()) {
            readJson(item, pages, depth + 1);
        }
    } else if (value.isObject()) {
        const auto object = value.toObject();
        if (const QUrl url(first(object, {"url", "link", "contentUrl", "href", "uri"})); isWeb(url)) {
            add(pages, {url, first(object, {"title", "name", "id"}),
                        first(object, {"snippet", "description", "summary", "highlights", "content", "text"}),
                        first(object, {"publishedDate", "date", "published", "createdAt", "lastModified"})});
        }
        for (const auto& member : object) {
            readJson(member, pages, depth + 1);
        }
    }
}

/// Lines such as "Title: …", "URL: …" and links of Markdown.
void readText(const QString& text, QList<Citation>& pages)
{
    static const QRegularExpression field(QStringLiteral("^[\\s*>#-]*(?:\\*\\*)?(title|url|link|published(?: date)?|date|text|highlights|description|summary|snippet)(?:\\*\\*)?\\s*:(?:\\*\\*)?\\s*(.*)$"),
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression markdown(QStringLiteral("\\[([^\\]\\n]{1,300})\\]\\((https?://[^)\\s]+)\\)"));
    static const QRegularExpression address(QStringLiteral("https?://[^\\s)>\\]\"'`]+"));
    Citation page;
    bool inText = false;
    const auto flush = [&] {
        if (!page.url.isEmpty()) {
            add(pages, page);
        }
        page = {};
        inText = false;
    };
    const auto lines = text.split(u'\n');
    for (const auto& line : lines) {
        if (const auto match = field.match(line); match.hasMatch()) {
            const QString name = match.captured(1).toLower();
            const QString value = match.captured(2).trimmed();
            if (name == QLatin1String("title")) {
                flush();
                page.title = value;
            } else if (name == QLatin1String("url") || name == QLatin1String("link")) {
                if (!page.url.isEmpty()) {
                    flush();
                }
                page.url = QUrl(address.match(value).captured(0));
            } else if (name.startsWith(QLatin1String("published")) || name == QLatin1String("date")) {
                page.date = value;
            } else {
                page.excerpt = value;
                inText = true;
            }
        } else if (inText && page.excerpt.size() < 400) {
            page.excerpt += u' ' + line.trimmed();
        }
    }
    flush();
    if (!pages.isEmpty()) {
        return;
    }
    for (const auto& line : lines) {
        bool found = false;
        for (auto it = markdown.globalMatch(line); it.hasNext(); found = true) {
            const auto match = it.next();
            add(pages, {QUrl(match.captured(2)), match.captured(1), QString(line).replace(markdown, QStringLiteral("\\1")).trimmed(), {}});
        }
        for (auto it = address.globalMatch(line); !found && it.hasNext();) {
            const QString url = it.next().captured(0);
            add(pages, {QUrl(url), {}, QString(line).remove(url).trimmed(), {}});
        }
    }
}

/// Messages of an answer, which is one JSON object or a stream of events.
QList<QJsonObject> messagesOf(const HttpResponse& response)
{
    QList<QJsonObject> messages;
    if (!response.headers.value("content-type").startsWith("text/event-stream")) {
        messages.append(QJsonDocument::fromJson(response.body).object());
        return messages;
    }
    QByteArray data;
    for (auto line : (response.body + '\n').split('\n')) {
        line = line.endsWith('\r') ? line.chopped(1) : line;
        if (line.startsWith("data:")) {
            data += line.mid(5).trimmed();
        } else if (line.isEmpty() && !data.isEmpty()) {
            messages.append(QJsonDocument::fromJson(data).object());
            data.clear();
        }
    }
    return messages;
}

/// The tool that searches: its name says it, and it needs one text only.
QJsonObject chooseTool(const QJsonArray& tools, const QString& wanted)
{
    QJsonObject best;
    int score = 0;
    for (const auto& item : tools) {
        const auto tool = item.toObject();
        const QString name = tool[QStringLiteral("name")].toString();
        if (!wanted.isEmpty()) {
            if (name == wanted) {
                return tool;
            }
            continue;
        }
        const auto needed = tool[QStringLiteral("inputSchema")][QStringLiteral("required")].toArray();
        int points = name.contains(QLatin1String("search"), Qt::CaseInsensitive) ? 4 : 0;
        points += points && name.contains(QLatin1String("web"), Qt::CaseInsensitive) ? 2 : 0;
        points += points && needed.size() <= 1 ? 1 : 0;
        points -= name.contains(QLatin1String("code"), Qt::CaseInsensitive) ? 1 : 0;
        if (points > score) {
            score = points;
            best = tool;
        }
    }
    return best;
}

} // namespace

QList<Citation> pagesOf(const QJsonObject& toolResult)
{
    QList<Citation> pages;
    readJson(toolResult[QStringLiteral("structuredContent")], pages);
    if (!pages.isEmpty()) {
        return pages;
    }
    for (const auto& block : toolResult[QStringLiteral("content")].toArray()) {
        if (block[QStringLiteral("type")].toString() == QLatin1String("resource_link")) {
            readJson(block, pages);
            continue;
        }
        const QString text = block[QStringLiteral("text")].toString();
        if (const auto document = QJsonDocument::fromJson(text.toUtf8()); !document.isNull()) {
            readJson(document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object()), pages);
        } else {
            readText(text, pages);
        }
    }
    return pages;
}

Result<QJsonObject> McpClient::post(const QJsonObject& message, const std::stop_token& stop)
{
    HttpRequest request;
    request.method = "POST";
    request.url = m_endpoint.url;
    request.headers = m_endpoint.headers;
    request.headers["Content-Type"] = "application/json";
    request.headers["Accept"] = "application/json, text/event-stream";
    const auto parameters = message[QStringLiteral("params")].toObject();
    if (m_modern) {
        request.headers["MCP-Protocol-Version"] = kModern;
        request.headers["Mcp-Method"] = message[QStringLiteral("method")].toString().toLatin1();
        if (const QString name = parameters[QStringLiteral("name")].toString(); !name.isEmpty()) {
            request.headers["Mcp-Name"] = name.toUtf8();
        }
    } else if (!m_server.version.isEmpty()) {
        request.headers["MCP-Protocol-Version"] = m_server.version.toLatin1();
    }
    if (!m_session.isEmpty()) {
        request.headers["Mcp-Session-Id"] = m_session;
    }
    request.body = QJsonDocument(message).toJson(QJsonDocument::Compact);
    request.timeout = m_endpoint.timeout;
    request.allowPrivate = m_endpoint.allowPrivate;
    request.redirects = false; // A redirection could give the question to somebody else.
    const auto response = m_http.send(request, stop);
    if (!response) {
        return std::unexpected(response.error());
    }
    if (const QByteArray session = response->headers.value("mcp-session-id"); !m_modern && !session.isEmpty()) {
        m_session = session;
    }
    if (response->status == 401 || response->status == 403) {
        return fail(ErrorCode::Auth, QStringLiteral("%1 refused the key, or needs one").arg(m_endpoint.url.host()));
    }
    if (!message.contains(QStringLiteral("id"))) {
        return QJsonObject();
    }
    for (const auto& answer : messagesOf(*response)) {
        if (answer.contains(QStringLiteral("error"))) {
            const auto error = answer[QStringLiteral("error")].toObject();
            return fail(ErrorCode::Unavailable, QStringLiteral("%1: %2").arg(m_endpoint.url.host(), error[QStringLiteral("message")].toString().left(300)));
        }
        if (answer[QStringLiteral("id")].toInt(-1) == message[QStringLiteral("id")].toInt() && answer[QStringLiteral("result")].isObject()) {
            return answer[QStringLiteral("result")].toObject();
        }
    }
    if (const auto accepted = checkStatus(response, request); !accepted) {
        return std::unexpected(accepted.error());
    }
    return fail(ErrorCode::Format, QStringLiteral("%1 does not speak the Model Context Protocol").arg(m_endpoint.url.host()));
}

Result<QJsonObject> McpClient::call(const QString& method, QJsonObject parameters, const std::stop_token& stop)
{
    if (m_modern) {
        parameters[QStringLiteral("_meta")] = QJsonObject{{QStringLiteral("io.modelcontextprotocol/protocolVersion"), QLatin1String(kModern)},
                                                          {QStringLiteral("io.modelcontextprotocol/clientInfo"), identity()},
                                                          {QStringLiteral("io.modelcontextprotocol/clientCapabilities"), QJsonObject()}};
    }
    return post({{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("id"), ++m_id}, {QStringLiteral("method"), method},
                 {QStringLiteral("params"), parameters}}, stop);
}

Status McpClient::open(const std::stop_token& stop)
{
    m_modern = true;
    const auto discovered = call(QStringLiteral("server/discover"), {}, stop);
    if (discovered && discovered->contains(QStringLiteral("supportedVersions"))) {
        const auto versions = (*discovered)[QStringLiteral("supportedVersions")].toArray();
        if (versions.contains(QLatin1String(kModern))) {
            m_server.version = QLatin1String(kModern);
            m_server.name = (*discovered)[QStringLiteral("_meta")][QStringLiteral("io.modelcontextprotocol/serverInfo")][QStringLiteral("name")].toString();
            return {};
        }
    }
    if (!discovered && (discovered.error().code == ErrorCode::Auth || discovered.error().code == ErrorCode::Cancelled || discovered.error().code == ErrorCode::Timeout)) {
        return std::unexpected(discovered.error());
    }
    // Any other error means a server of the previous generation, which opens a session.
    m_modern = false;
    const auto opened = call(QStringLiteral("initialize"), {{QStringLiteral("protocolVersion"), QLatin1String(kLegacy)},
                                                            {QStringLiteral("capabilities"), QJsonObject()}, {QStringLiteral("clientInfo"), identity()}}, stop);
    if (!opened) {
        return std::unexpected(opened.error());
    }
    m_server.version = (*opened)[QStringLiteral("protocolVersion")].toString();
    m_server.name = (*opened)[QStringLiteral("serverInfo")][QStringLiteral("name")].toString();
    const auto confirmed = post({{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("method"), QStringLiteral("notifications/initialized")}}, stop);
    return confirmed ? Status{} : std::unexpected(confirmed.error());
}

Result<McpClient::Server> McpClient::connect(std::stop_token stop)
{
    if (const auto opened = open(stop); !opened) {
        return std::unexpected(opened.error());
    }
    QJsonArray tools;
    QString cursor;
    for (int page = 0; page < 10; ++page) {
        const auto list = call(QStringLiteral("tools/list"), cursor.isEmpty() ? QJsonObject() : QJsonObject{{QStringLiteral("cursor"), cursor}}, stop);
        if (!list) {
            return std::unexpected(list.error());
        }
        for (const auto& tool : (*list)[QStringLiteral("tools")].toArray()) {
            tools.append(tool);
            m_server.tools.append(tool[QStringLiteral("name")].toString());
        }
        cursor = (*list)[QStringLiteral("nextCursor")].toString();
        if (cursor.isEmpty()) {
            break;
        }
    }
    m_tool = chooseTool(tools, m_endpoint.tool);
    m_server.searchTool = m_tool.value(QStringLiteral("name")).toString();
    return m_server;
}

Result<ModelAnswer> McpClient::search(const QString& text, int maxResults, std::stop_token stop)
{
    if (m_server.version.isEmpty()) {
        if (const auto connected = connect(stop); !connected) {
            return std::unexpected(connected.error());
        }
    }
    if (m_tool.isEmpty()) {
        return fail(ErrorCode::Unavailable, QStringLiteral("%1 offers no search tool").arg(m_endpoint.url.host()));
    }
    // The names of the arguments are free: the schema of the tool gives them.
    const auto schema = m_tool.value(QStringLiteral("inputSchema")).toObject();
    const auto properties = schema[QStringLiteral("properties")].toObject();
    QJsonObject arguments;
    QString question;
    for (const char* name : {"query", "q", "question", "search", "text"}) {
        question = question.isEmpty() && properties.contains(QLatin1String(name)) ? QLatin1String(name) : question;
    }
    for (const auto& name : schema[QStringLiteral("required")].toArray()) {
        const auto property = properties[name.toString()].toObject();
        if (property[QStringLiteral("type")].toString() == QLatin1String("string") && !property.contains(QStringLiteral("enum"))) {
            question = question.isEmpty() ? name.toString() : question;
        }
    }
    if (question.isEmpty()) {
        return fail(ErrorCode::Unavailable, QStringLiteral("%1: the tool %2 is not a text search").arg(m_endpoint.url.host(), m_server.searchTool));
    }
    arguments[question] = text;
    for (const char* name : {"numResults", "num_results", "max_results", "maxResults", "limit", "count", "results_limit"}) {
        const auto property = properties[QLatin1String(name)].toObject();
        if (!property.isEmpty()) {
            const int maximum = property[QStringLiteral("maximum")].toInt(20);
            arguments[QLatin1String(name)] = std::min(maxResults, std::max(1, maximum));
            break;
        }
    }
    const auto result = call(QStringLiteral("tools/call"), {{QStringLiteral("name"), m_server.searchTool}, {QStringLiteral("arguments"), arguments}}, stop);
    if (!result) {
        return std::unexpected(result.error());
    }
    ModelAnswer answer;
    for (const auto& block : (*result)[QStringLiteral("content")].toArray()) {
        answer.text += block[QStringLiteral("text")].toString() + u'\n';
    }
    if ((*result)[QStringLiteral("isError")].toBool() || (*result)[QStringLiteral("resultType")].toString() == QLatin1String("input_required")) {
        return fail(ErrorCode::Unavailable, QStringLiteral("%1: %2").arg(m_endpoint.url.host(), answer.text.simplified().left(300)));
    }
    answer.citations = pagesOf(*result);
    return answer;
}

} // namespace mse
