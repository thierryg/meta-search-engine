#include "core/McpServer.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>

namespace mse {
namespace {

constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParameters = -32602;
constexpr int kUnsupportedVersion = -32022;
constexpr int kListLifetime = 3600000; ///< Milliseconds. The tools never change.
constexpr char kModern[] = "2026-07-28";

const QStringList& legacyVersions()
{
    static const QStringList versions{QStringLiteral("2025-11-25"), QStringLiteral("2025-06-18"), QStringLiteral("2025-03-26"), QStringLiteral("2024-11-05")};
    return versions;
}

QJsonObject error(int code, const QString& message, const QJsonObject& data = {})
{
    QJsonObject content{{QStringLiteral("code"), code}, {QStringLiteral("message"), message}};
    if (!data.isEmpty()) {
        content[QStringLiteral("data")] = data;
    }
    return {{QStringLiteral("error"), content}};
}

QJsonObject identity()
{
    return {{QStringLiteral("name"), QStringLiteral("meta-search-engine")}, {QStringLiteral("title"), QStringLiteral("Meta Search Engine")},
            {QStringLiteral("version"), QStringLiteral(MSE_VERSION)}};
}

} // namespace

QByteArray McpServer::handle(const QByteArray& line) const
{
    QJsonParseError problem;
    const auto document = QJsonDocument::fromJson(line, &problem);
    QJsonObject reply;
    if (problem.error != QJsonParseError::NoError) {
        reply = error(kParseError, QStringLiteral("Parse error"));
        reply[QStringLiteral("id")] = QJsonValue::Null;
    } else {
        const auto request = document.object();
        if (request.contains(QStringLiteral("method")) && !request.contains(QStringLiteral("id"))) {
            return {}; // Notification.
        }
        reply = answer(request);
        reply[QStringLiteral("id")] = request[QStringLiteral("id")];
    }
    reply[QStringLiteral("jsonrpc")] = QStringLiteral("2.0");
    return QJsonDocument(reply).toJson(QJsonDocument::Compact);
}

QJsonObject McpServer::answer(const QJsonObject& request) const
{
    const QString method = request[QStringLiteral("method")].toString();
    const auto parameters = request[QStringLiteral("params")].toObject();
    if (request[QStringLiteral("jsonrpc")].toString() != QLatin1String("2.0") || method.isEmpty()) {
        return error(kInvalidRequest, QStringLiteral("Invalid request"));
    }
    const QString version = parameters[QStringLiteral("_meta")][QStringLiteral("io.modelcontextprotocol/protocolVersion")].toString();
    const bool modern = version == QLatin1String(kModern);
    if (!version.isEmpty() && !modern && !legacyVersions().contains(version)) {
        QStringList supported{QLatin1String(kModern)};
        return error(kUnsupportedVersion, QStringLiteral("Unsupported protocol version"),
                     {{QStringLiteral("supported"), QJsonArray::fromStringList(supported + legacyVersions())}, {QStringLiteral("requested"), version}});
    }
    const QJsonObject capabilities{{QStringLiteral("tools"), QJsonObject()}};
    QJsonObject result;
    if (method == QLatin1String("server/discover")) {
        result = {{QStringLiteral("supportedVersions"), QJsonArray{QLatin1String(kModern)}}, {QStringLiteral("capabilities"), capabilities},
                  {QStringLiteral("instructions"), m_instructions}, {QStringLiteral("ttlMs"), kListLifetime}, {QStringLiteral("cacheScope"), QStringLiteral("public")}};
    } else if (method == QLatin1String("initialize")) {
        const QString wanted = parameters[QStringLiteral("protocolVersion")].toString();
        return {{QStringLiteral("result"), QJsonObject{{QStringLiteral("protocolVersion"), legacyVersions().contains(wanted) ? wanted : legacyVersions().first()},
                                                       {QStringLiteral("capabilities"), capabilities}, {QStringLiteral("serverInfo"), identity()},
                                                       {QStringLiteral("instructions"), m_instructions}}}};
    } else if (method == QLatin1String("ping")) {
        result = {};
    } else if (method == QLatin1String("tools/list")) {
        QJsonArray tools;
        for (const auto& tool : m_tools) {
            tools.append(QJsonObject{{QStringLiteral("name"), tool.name}, {QStringLiteral("title"), tool.title}, {QStringLiteral("description"), tool.description},
                                     {QStringLiteral("inputSchema"), tool.schema}, {QStringLiteral("annotations"), QJsonObject{{QStringLiteral("readOnlyHint"), true}, {QStringLiteral("openWorldHint"), true}}}});
        }
        result = {{QStringLiteral("tools"), tools}};
        if (modern) {
            result[QStringLiteral("ttlMs")] = kListLifetime;
            result[QStringLiteral("cacheScope")] = QStringLiteral("public");
        }
    } else if (method == QLatin1String("tools/call")) {
        result = call(parameters);
        if (result.contains(QStringLiteral("error"))) {
            return result;
        }
    } else {
        return error(kMethodNotFound, QStringLiteral("Method not found"));
    }
    if (modern) {
        result[QStringLiteral("resultType")] = QStringLiteral("complete");
        result[QStringLiteral("_meta")] = QJsonObject{{QStringLiteral("io.modelcontextprotocol/serverInfo"), identity()}};
    }
    return {{QStringLiteral("result"), result}};
}

QJsonObject McpServer::call(const QJsonObject& parameters) const
{
    const auto tool = std::ranges::find(m_tools, parameters[QStringLiteral("name")].toString(), &McpTool::name);
    if (tool == m_tools.end()) {
        return error(kInvalidParameters, QStringLiteral("Unknown tool"));
    }
    const auto answer = tool->run(parameters[QStringLiteral("arguments")].toObject());
    const QString text = answer ? QString::fromUtf8(QJsonDocument(*answer).toJson(QJsonDocument::Compact)) : answer.error().message;
    QJsonObject result{{QStringLiteral("content"), QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("text")}, {QStringLiteral("text"), text}}}},
                       {QStringLiteral("isError"), !answer}};
    if (answer) {
        result[QStringLiteral("structuredContent")] = *answer;
    }
    return result;
}

} // namespace mse
