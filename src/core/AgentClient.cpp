#include "core/AgentClient.h"

#include "core/Files.h"
#include "core/McpClient.h"

#include <QDate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace mse {
namespace {

constexpr int kMaxTokens = 16000;
constexpr int kMaxPauses = 5;
constexpr char kSchemaName[] = "answer";

/// Line of a text around a position, without the marks of Markdown.
QString lineAround(const QString& text, qsizetype position)
{
    static const QRegularExpression links(QStringLiteral("\\(?\\[+([^\\]]*)\\]+\\([^)]*\\)\\)?"));
    static const QRegularExpression marks(QStringLiteral("^[\\s\\d.*#>-]+|\\*\\*|[`_]{2,}"));
    position = std::clamp<qsizetype>(position, 0, std::max<qsizetype>(0, text.size() - 1));
    const qsizetype begin = position == 0 ? 0 : text.lastIndexOf(u'\n', position - 1) + 1;
    const qsizetype end = text.indexOf(u'\n', position);
    return text.mid(begin, end < 0 ? -1 : end - begin).remove(links).remove(marks).simplified().left(500);
}

/// Annotations "url_citation", which OpenAI, xAI and Google share.
void readAnnotations(const QJsonObject& content, ModelAnswer& answer)
{
    const QString text = content[QStringLiteral("text")].toString();
    for (const auto& annotation : content[QStringLiteral("annotations")].toArray()) {
        if (annotation[QStringLiteral("type")].toString() == QLatin1String("url_citation")) {
            answer.citations.append({QUrl(annotation[QStringLiteral("url")].toString()), annotation[QStringLiteral("title")].toString(),
                                     lineAround(text, annotation[QStringLiteral("start_index")].toInt()), {}});
        }
    }
    answer.text += text;
}

/// Anthropic: Messages.
class ClaudeProtocol final : public AgentProtocol
{
public:
    AgentAbilities abilities() const override { return {true, true}; }
    QString path() const override { return QStringLiteral("/v1/messages"); }
    QString modelsPath() const override { return QStringLiteral("/v1/models?limit=100"); }
    QMap<QByteArray, QByteArray> headers(const QByteArray& key) const override
    {
        // The second header lets another model answer when a safety filter stops the first one.
        return {{"x-api-key", key}, {"anthropic-version", "2026-10-21"}, {"anthropic-beta", "server-side-fallback-2026-07-01"}};
    }
    QJsonObject body(const QString& model, const ModelRequest& request) const override
    {
        QJsonObject output{{QStringLiteral("effort"), QStringLiteral("low")}};
        if (!request.schema.isEmpty()) {
            output[QStringLiteral("format")] = QJsonObject{{QStringLiteral("type"), QStringLiteral("json_schema")}, {QStringLiteral("schema"), withoutLimits(request.schema)}};
        }
        QJsonObject body{{QStringLiteral("model"), model},
                         {QStringLiteral("max_tokens"), kMaxTokens},
                         {QStringLiteral("system"), request.system},
                         {QStringLiteral("messages"), QJsonArray{QJsonObject{{QStringLiteral("role"), QStringLiteral("user")}, {QStringLiteral("content"), request.user}}}},
                         {QStringLiteral("output_config"), output}};
        if (!model.contains(QLatin1String("haiku"))) {
            body[QStringLiteral("fallbacks")] = QStringLiteral("default");
        }
        if (request.webSearch) {
            body[QStringLiteral("tools")] = QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("web_search_20260318")},
                                                                   {QStringLiteral("name"), QStringLiteral("web_search")}, {QStringLiteral("max_uses"), 3}}};
        }
        return body;
    }
    Result<ModelAnswer> read(const QJsonObject& answer) const override
    {
        const QString reason = answer[QStringLiteral("stop_reason")].toString();
        if (reason == QLatin1String("refusal")) {
            return fail(ErrorCode::Unavailable, QStringLiteral("Claude declined this request"));
        }
        if (reason == QLatin1String("schema_enforcement_failed") || reason == QLatin1String("max_tokens")) {
            return fail(ErrorCode::Format, QStringLiteral("Claude did not finish its answer (%1)").arg(reason));
        }
        ModelAnswer result;
        QList<Citation> found;
        for (const auto& block : answer[QStringLiteral("content")].toArray()) {
            const QString type = block[QStringLiteral("type")].toString();
            if (type == QLatin1String("text")) {
                result.text += block[QStringLiteral("text")].toString();
                for (const auto& citation : block[QStringLiteral("citations")].toArray()) {
                    result.citations.append({QUrl(citation[QStringLiteral("url")].toString()), citation[QStringLiteral("title")].toString(),
                                             citation[QStringLiteral("cited_text")].toString(), {}});
                }
            } else if (type == QLatin1String("web_search_tool_result")) {
                const auto content = block[QStringLiteral("content")]; // An object describes an error.
                for (const auto& page : content.toArray()) {
                    found.append({QUrl(page[QStringLiteral("url")].toString()), page[QStringLiteral("title")].toString(), {}, page[QStringLiteral("page_age")].toString()});
                }
            }
        }
        result.citations += found; // The pages that the answer cites come first.
        result.inputTokens = answer[QStringLiteral("usage")][QStringLiteral("input_tokens")].toInteger();
        result.outputTokens = answer[QStringLiteral("usage")][QStringLiteral("output_tokens")].toInteger();
        return result;
    }
    QJsonObject resume(const QJsonObject& body, const QJsonObject& answer) const override
    {
        if (answer[QStringLiteral("stop_reason")].toString() != QLatin1String("pause_turn")) {
            return {};
        }
        QJsonObject next = body;
        auto messages = body[QStringLiteral("messages")].toArray();
        messages.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("assistant")}, {QStringLiteral("content"), answer[QStringLiteral("content")]}});
        next[QStringLiteral("messages")] = messages;
        if (const QString container = answer[QStringLiteral("container")][QStringLiteral("id")].toString(); !container.isEmpty()) {
            next[QStringLiteral("container")] = container;
        }
        return next;
    }

private:
    /// The limits of length are not part of the schemas that Claude enforces.
    static QJsonObject withoutLimits(QJsonObject schema)
    {
        schema.remove(QStringLiteral("maxLength"));
        schema.remove(QStringLiteral("maxItems"));
        if (schema.contains(QStringLiteral("items"))) {
            schema[QStringLiteral("items")] = withoutLimits(schema[QStringLiteral("items")].toObject());
        }
        auto properties = schema[QStringLiteral("properties")].toObject();
        for (auto it = properties.begin(); it != properties.end(); ++it) {
            it.value() = withoutLimits(it.value().toObject());
        }
        if (!properties.isEmpty()) {
            schema[QStringLiteral("properties")] = properties;
        }
        return schema;
    }
};

/// OpenAI and xAI: Responses.
class ResponsesProtocol final : public AgentProtocol
{
public:
    AgentAbilities abilities() const override { return {true, true}; }
    QString path() const override { return QStringLiteral("/v1/responses"); }
    QString modelsPath() const override { return QStringLiteral("/v1/models"); }
    QJsonObject body(const QString& model, const ModelRequest& request) const override
    {
        QJsonObject body{{QStringLiteral("model"), model},
                         {QStringLiteral("store"), false},
                         {QStringLiteral("max_output_tokens"), kMaxTokens},
                         {QStringLiteral("input"), QJsonArray{QJsonObject{{QStringLiteral("role"), QStringLiteral("system")}, {QStringLiteral("content"), request.system}},
                                                              QJsonObject{{QStringLiteral("role"), QStringLiteral("user")}, {QStringLiteral("content"), request.user}}}}};
        if (request.webSearch) {
            body[QStringLiteral("tools")] = QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("web_search")}}};
        }
        if (!request.schema.isEmpty()) {
            body[QStringLiteral("text")] = QJsonObject{{QStringLiteral("format"), QJsonObject{{QStringLiteral("type"), QStringLiteral("json_schema")},
                {QStringLiteral("name"), QLatin1String(kSchemaName)}, {QStringLiteral("strict"), true}, {QStringLiteral("schema"), request.schema}}}};
        }
        return body;
    }
    Result<ModelAnswer> read(const QJsonObject& answer) const override
    {
        ModelAnswer result;
        for (const auto& item : answer[QStringLiteral("output")].toArray()) {
            for (const auto& content : item[QStringLiteral("content")].toArray()) {
                if (content[QStringLiteral("type")].toString() == QLatin1String("refusal")) {
                    return fail(ErrorCode::Unavailable, QStringLiteral("The agent declined this request"));
                }
                if (content[QStringLiteral("type")].toString() == QLatin1String("output_text")) {
                    readAnnotations(content.toObject(), result);
                }
            }
        }
        result.inputTokens = answer[QStringLiteral("usage")][QStringLiteral("input_tokens")].toInteger();
        result.outputTokens = answer[QStringLiteral("usage")][QStringLiteral("output_tokens")].toInteger();
        return result;
    }
};

/// Google: Interactions.
class GeminiProtocol final : public AgentProtocol
{
public:
    AgentAbilities abilities() const override { return {true, true}; }
    QString path() const override { return QStringLiteral("/v1beta/interactions"); }
    QString modelsPath() const override { return QStringLiteral("/v1beta/models?pageSize=200"); }
    QMap<QByteArray, QByteArray> headers(const QByteArray& key) const override
    {
        return {{"x-goog-api-key", key}, {"Api-Revision", "2026-05-20"}};
    }
    QJsonObject body(const QString& model, const ModelRequest& request) const override
    {
        QJsonObject body{{QStringLiteral("model"), model}, {QStringLiteral("store"), false},
                         {QStringLiteral("system_instruction"), request.system}, {QStringLiteral("input"), request.user}};
        if (request.webSearch) {
            body[QStringLiteral("tools")] = QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("google_search")}}};
        }
        if (!request.schema.isEmpty()) {
            body[QStringLiteral("response_format")] = QJsonObject{{QStringLiteral("type"), QStringLiteral("text")},
                {QStringLiteral("mime_type"), QStringLiteral("application/json")}, {QStringLiteral("schema"), request.schema}};
        }
        return body;
    }
    Result<ModelAnswer> read(const QJsonObject& answer) const override
    {
        ModelAnswer result;
        for (const auto& step : answer[QStringLiteral("steps")].toArray()) {
            if (step[QStringLiteral("type")].toString() == QLatin1String("model_output")) {
                for (const auto& content : step[QStringLiteral("content")].toArray()) {
                    readAnnotations(content.toObject(), result);
                }
            }
        }
        const auto usage = answer[QStringLiteral("usage")];
        result.inputTokens = usage[QStringLiteral("total_input_tokens")].toInteger();
        result.outputTokens = usage[QStringLiteral("total_output_tokens")].toInteger();
        return result;
    }
};

/// Mistral: Conversations, the only interface with a web search.
class MistralProtocol final : public AgentProtocol
{
public:
    AgentAbilities abilities() const override { return {true, true}; }
    QString path() const override { return QStringLiteral("/v1/conversations"); }
    QString modelsPath() const override { return QStringLiteral("/v1/models"); }
    QJsonObject body(const QString& model, const ModelRequest& request) const override
    {
        QJsonObject body{{QStringLiteral("model"), model}, {QStringLiteral("store"), false}, {QStringLiteral("stream"), false},
                         {QStringLiteral("instructions"), request.system}, {QStringLiteral("inputs"), request.user}};
        if (request.webSearch) {
            body[QStringLiteral("tools")] = QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("web_search")}}};
        }
        if (!request.schema.isEmpty()) {
            body[QStringLiteral("completion_args")] = QJsonObject{{QStringLiteral("response_format"), QJsonObject{{QStringLiteral("type"), QStringLiteral("json_schema")},
                {QStringLiteral("json_schema"), QJsonObject{{QStringLiteral("name"), QLatin1String(kSchemaName)}, {QStringLiteral("strict"), true}, {QStringLiteral("schema"), request.schema}}}}}};
        }
        return body;
    }
    Result<ModelAnswer> read(const QJsonObject& answer) const override
    {
        ModelAnswer result;
        for (const auto& output : answer[QStringLiteral("outputs")].toArray()) {
            if (output[QStringLiteral("type")].toString() != QLatin1String("message.output")) {
                continue;
            }
            const auto content = output[QStringLiteral("content")];
            result.text += content.toString();
            for (const auto& chunk : content.toArray()) {
                if (chunk[QStringLiteral("type")].toString() == QLatin1String("tool_reference")) {
                    result.citations.append({QUrl(chunk[QStringLiteral("url")].toString()), chunk[QStringLiteral("title")].toString(),
                                             lineAround(result.text, result.text.size() - 1), {}});
                } else {
                    result.text += chunk[QStringLiteral("text")].toString();
                }
            }
        }
        result.inputTokens = answer[QStringLiteral("usage")][QStringLiteral("prompt_tokens")].toInteger();
        result.outputTokens = answer[QStringLiteral("usage")][QStringLiteral("completion_tokens")].toInteger();
        return result;
    }
};

/// Perplexity: Search, which returns pages without a language model.
class PerplexityProtocol final : public AgentProtocol
{
public:
    AgentAbilities abilities() const override { return {true, false}; }
    QString path() const override { return QStringLiteral("/search"); }
    QString modelsPath() const override { return {}; }
    QJsonObject body(const QString&, const ModelRequest& request) const override
    {
        return {{QStringLiteral("query"), request.user}, {QStringLiteral("max_results"), std::clamp(request.maxResults, 1, 20)}};
    }
    Result<ModelAnswer> read(const QJsonObject& answer) const override
    {
        ModelAnswer result;
        for (const auto& page : answer[QStringLiteral("results")].toArray()) {
            result.citations.append({QUrl(page[QStringLiteral("url")].toString()), page[QStringLiteral("title")].toString(),
                                     page[QStringLiteral("snippet")].toString(), page[QStringLiteral("date")].toString()});
        }
        return result;
    }
};

/// "Chat completions", spoken by DeepSeek, Ollama, llama.cpp, LM Studio, vLLM and others. It has
/// no web search: these models serve the assistant.
class ChatProtocol final : public AgentProtocol
{
public:
    AgentAbilities abilities() const override { return {false, true}; }
    QString path() const override { return QStringLiteral("/v1/chat/completions"); }
    QString modelsPath() const override { return QStringLiteral("/v1/models"); }
    QMap<QByteArray, QByteArray> headers(const QByteArray& key) const override
    {
        return key.isEmpty() ? QMap<QByteArray, QByteArray>() : AgentProtocol::headers(key);
    }
    QJsonObject body(const QString& model, const ModelRequest& request) const override
    {
        QString system = request.system;
        QJsonObject body{{QStringLiteral("model"), model}, {QStringLiteral("stream"), false}, {QStringLiteral("temperature"), 0}};
        if (!request.schema.isEmpty()) {
            // Not every server enforces the schema, so the model also reads it.
            system += QStringLiteral("\nAnswer only with a JSON object that follows this schema: ") +
                      QString::fromUtf8(QJsonDocument(request.schema).toJson(QJsonDocument::Compact));
            body[QStringLiteral("response_format")] = QJsonObject{{QStringLiteral("type"), QStringLiteral("json_schema")},
                {QStringLiteral("json_schema"), QJsonObject{{QStringLiteral("name"), QLatin1String(kSchemaName)}, {QStringLiteral("strict"), true}, {QStringLiteral("schema"), request.schema}}}};
        }
        body[QStringLiteral("messages")] = QJsonArray{QJsonObject{{QStringLiteral("role"), QStringLiteral("system")}, {QStringLiteral("content"), system}},
                                                      QJsonObject{{QStringLiteral("role"), QStringLiteral("user")}, {QStringLiteral("content"), request.user}}};
        return body;
    }
    Result<ModelAnswer> read(const QJsonObject& answer) const override
    {
        ModelAnswer result;
        result.text = answer[QStringLiteral("choices")][0][QStringLiteral("message")][QStringLiteral("content")].toString();
        result.inputTokens = answer[QStringLiteral("usage")][QStringLiteral("prompt_tokens")].toInteger();
        result.outputTokens = answer[QStringLiteral("usage")][QStringLiteral("completion_tokens")].toInteger();
        return result;
    }
};

const QMap<QString, const AgentProtocol*>& protocols()
{
    static const ClaudeProtocol claude;
    static const ResponsesProtocol responses;
    static const GeminiProtocol gemini;
    static const MistralProtocol mistral;
    static const PerplexityProtocol perplexity;
    static const ChatProtocol chat;
    static const QMap<QString, const AgentProtocol*> table{
        {QStringLiteral("claude"), &claude}, {QStringLiteral("responses"), &responses}, {QStringLiteral("gemini"), &gemini},
        {QStringLiteral("mistral"), &mistral}, {QStringLiteral("perplexity"), &perplexity}, {QStringLiteral("chat"), &chat}};
    return table;
}

/// Explanation that the agent gives with an error status.
QString problemOf(const QByteArray& body)
{
    auto root = QJsonDocument::fromJson(body);
    const auto object = root.isArray() ? root.array().first().toObject() : root.object();
    for (const auto& value : {object[QStringLiteral("error")][QStringLiteral("message")], object[QStringLiteral("error")], object[QStringLiteral("message")], object[QStringLiteral("detail")]}) {
        if (value.isString()) {
            return value.toString().simplified().left(300);
        }
    }
    return {};
}

Status verify(const Source& agent, const Result<HttpResponse>& response, const HttpRequest& request)
{
    auto status = checkStatus(response, request);
    if (!status && response) {
        Error error = status.error();
        const QString detail = problemOf(response->body);
        error.message = QStringLiteral("%1: %2").arg(agent.name, detail.isEmpty() ? QStringLiteral("HTTP status %1").arg(response->status) : detail);
        return std::unexpected(error);
    }
    return status;
}

HttpRequest requestFor(const Source& agent, const Credentials& credentials, const AgentProtocol& protocol, const QString& path)
{
    HttpRequest request;
    const QString base = agent.url.endsWith(u'/') ? agent.url.chopped(1) : agent.url;
    request.url = QUrl(base + path);
    request.headers = protocol.headers(credentials.password.toUtf8());
    request.timeout = std::chrono::seconds(agent.timeout);
    request.allowPrivate = agent.isLocal();
    request.viaTor = agent.isOnion();
    request.redirects = false; // The key and the question are for this server only.
    return request;
}

McpEndpoint endpointOf(const Source& agent, const Credentials& credentials)
{
    McpEndpoint endpoint{QUrl(agent.url), {}, std::chrono::seconds(agent.timeout), agent.isLocal(), agent.options[QStringLiteral("tool")].toString()};
    if (!credentials.password.isEmpty()) {
        const QByteArray header = agent.options[QStringLiteral("keyHeader")].toString().toLatin1();
        const QByteArray key = credentials.password.toUtf8();
        endpoint.headers[header.isEmpty() ? QByteArray("Authorization") : header] = header.isEmpty() ? "Bearer " + key : key;
    }
    return endpoint;
}

} // namespace

QMap<QByteArray, QByteArray> AgentProtocol::headers(const QByteArray& key) const
{
    return {{"Authorization", "Bearer " + key}};
}

QJsonObject AgentProtocol::resume(const QJsonObject&, const QJsonObject&) const
{
    return {};
}

const AgentProtocol* findProtocol(const QString& name)
{
    return protocols().value(name, nullptr);
}

bool isAgentProtocol(const QString& name)
{
    return name == QLatin1String("mcp") || protocols().contains(name);
}

AgentAbilities abilitiesOf(const Source& agent)
{
    const QString name = agent.options[QStringLiteral("protocol")].toString();
    const auto* protocol = findProtocol(name);
    return protocol ? protocol->abilities() : AgentAbilities{name == QLatin1String("mcp"), false};
}

QString modelOf(const Source& agent)
{
    return agent.options[QStringLiteral("model")].toString();
}

Result<ModelAnswer> AgentClient::ask(const Source& agent, const Credentials& credentials, const ModelRequest& request, std::stop_token stop) const
{
    const QString name = agent.options[QStringLiteral("protocol")].toString();
    if (!agent.auth.isEmpty() && credentials.password.isEmpty()) {
        return fail(ErrorCode::Auth, QStringLiteral("%1 needs a key").arg(agent.name));
    }
    if (name == QLatin1String("mcp")) {
        return McpClient(m_http, endpointOf(agent, credentials)).search(request.user, request.maxResults, std::move(stop));
    }
    const auto* protocol = findProtocol(name);
    if (!protocol) {
        return fail(ErrorCode::Unavailable, QStringLiteral("%1 uses an unknown protocol").arg(agent.name));
    }
    HttpRequest message = requestFor(agent, credentials, *protocol, protocol->path());
    message.method = "POST";
    message.headers["Content-Type"] = "application/json";
    QJsonObject body = protocol->body(modelOf(agent), request);
    ModelAnswer complete;
    for (int turn = 0; turn <= kMaxPauses; ++turn) {
        message.body = QJsonDocument(body).toJson(QJsonDocument::Compact);
        const auto response = m_http.send(message, stop);
        if (const auto accepted = verify(agent, response, message); !accepted) {
            return std::unexpected(accepted.error());
        }
        const auto root = QJsonDocument::fromJson(response->body).object();
        auto answer = protocol->read(root);
        if (!answer) {
            return answer;
        }
        complete.text += answer->text;
        complete.citations += answer->citations;
        complete.inputTokens += answer->inputTokens;
        complete.outputTokens += answer->outputTokens;
        body = protocol->resume(body, root);
        if (body.isEmpty()) {
            break;
        }
    }
    return complete;
}

Result<AgentClient::Check> AgentClient::check(const Source& agent, const Credentials& credentials, std::stop_token stop) const
{
    if (!agent.auth.isEmpty() && credentials.password.isEmpty()) {
        return fail(ErrorCode::Auth, QStringLiteral("%1 needs a key").arg(agent.name));
    }
    const QString name = agent.options[QStringLiteral("protocol")].toString();
    if (name == QLatin1String("mcp")) {
        const auto server = McpClient(m_http, endpointOf(agent, credentials)).connect(std::move(stop));
        if (!server) {
            return std::unexpected(server.error());
        }
        if (server->searchTool.isEmpty()) {
            return fail(ErrorCode::Unavailable, QStringLiteral("%1 offers no search tool").arg(agent.name));
        }
        return Check{QStringLiteral("MCP %1, %2").arg(server->version, server->searchTool), {}, true};
    }
    const auto* protocol = findProtocol(name);
    if (!protocol) {
        return fail(ErrorCode::Unavailable, QStringLiteral("%1 uses an unknown protocol").arg(agent.name));
    }
    if (protocol->modelsPath().isEmpty()) {
        return Check{{}, {}, false};
    }
    HttpRequest request = requestFor(agent, credentials, *protocol, protocol->modelsPath());
    request.timeout = std::chrono::seconds(15);
    const auto response = m_http.send(request, stop);
    if (const auto accepted = verify(agent, response, request); !accepted) {
        return std::unexpected(accepted.error());
    }
    const auto root = QJsonDocument::fromJson(response->body).object();
    Check check;
    const auto list = root.contains(QStringLiteral("data")) ? root[QStringLiteral("data")].toArray() : root[QStringLiteral("models")].toArray();
    for (const auto& model : list) {
        const QString id = model[QStringLiteral("id")].toString(model[QStringLiteral("name")].toString());
        check.models.append(id.startsWith(QLatin1String("models/")) ? id.mid(7) : id);
    }
    check.models.removeDuplicates();
    check.models.sort();
    const QString model = modelOf(agent);
    if (agent.isLocal() && !check.models.isEmpty() && !check.models.contains(model)) {
        return fail(ErrorCode::NotFound, QStringLiteral("%1 does not have the model %2").arg(agent.name, model));
    }
    check.summary = model;
    return check;
}

AgentLedger::AgentLedger(QString file) : m_file(std::move(file))
{
    m_months = QJsonDocument::fromJson(readFile(m_file).value_or(QByteArray())).object();
}

static QString currentMonth()
{
    return QDate::currentDate().toString(QStringLiteral("yyyy-MM"));
}

AgentLedger::Usage AgentLedger::usage(const QString& agent) const
{
    const QMutexLocker lock(&m_mutex);
    const auto entry = m_months[currentMonth()][agent];
    return {entry[QStringLiteral("requests")].toInt(), entry[QStringLiteral("input")].toInteger(), entry[QStringLiteral("output")].toInteger()};
}

Status AgentLedger::reserve(const QString& agent, int monthlyLimit)
{
    const QMutexLocker lock(&m_mutex);
    auto month = m_months[currentMonth()].toObject();
    auto entry = month[agent].toObject();
    const int requests = entry[QStringLiteral("requests")].toInt();
    if (monthlyLimit > 0 && requests >= monthlyLimit) {
        return fail(ErrorCode::Blocked, QStringLiteral("The monthly limit of %1 requests is reached for this agent").arg(monthlyLimit));
    }
    entry[QStringLiteral("requests")] = requests + 1;
    month[agent] = entry;
    m_months[currentMonth()] = month;
    save();
    return {};
}

void AgentLedger::record(const QString& agent, const ModelAnswer& answer)
{
    const QMutexLocker lock(&m_mutex);
    auto month = m_months[currentMonth()].toObject();
    auto entry = month[agent].toObject();
    entry[QStringLiteral("input")] = entry[QStringLiteral("input")].toInteger() + answer.inputTokens;
    entry[QStringLiteral("output")] = entry[QStringLiteral("output")].toInteger() + answer.outputTokens;
    month[agent] = entry;
    m_months[currentMonth()] = month;
    save();
}

void AgentLedger::save() const
{
    if (const auto saved = writeFile(m_file, QJsonDocument(m_months).toJson()); !saved) {
        qWarning("%s", qPrintable(saved.error().message));
    }
}

} // namespace mse
