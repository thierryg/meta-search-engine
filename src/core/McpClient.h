/// @file McpClient.h
/// Client of the Model Context Protocol, over HTTP. An agent offers its search as a tool.
#pragma once

#include "core/Http.h"
#include "core/LanguageModel.h"

namespace mse {

/// Address and key of a server.
struct McpEndpoint
{
    QUrl url;
    QMap<QByteArray, QByteArray> headers; ///< Authentication.
    std::chrono::milliseconds timeout{30000};
    bool allowPrivate{false};
    QString tool; ///< Name of the search tool. Empty for an automatic choice.
};

/// Speaks the version 2026-07-28 of the protocol, and the previous ones that open a session.
/// One object serves one conversation, in one thread.
class McpClient
{
public:
    McpClient(HttpClient& http, McpEndpoint endpoint) : m_http(http), m_endpoint(std::move(endpoint)) {}

    struct Server
    {
        QString name;
        QString version; ///< Version of the protocol.
        QStringList tools;
        QString searchTool; ///< Tool used by search(). Empty when there is none.
    };
    /// Connects and reads the list of the tools.
    [[nodiscard]] Result<Server> connect(std::stop_token stop = {});
    /// Connects when it is needed, then calls the search tool.
    [[nodiscard]] Result<ModelAnswer> search(const QString& text, int maxResults, std::stop_token stop = {});

private:
    [[nodiscard]] Result<QJsonObject> call(const QString& method, QJsonObject parameters, const std::stop_token& stop);
    [[nodiscard]] Result<QJsonObject> post(const QJsonObject& message, const std::stop_token& stop);
    [[nodiscard]] Status open(const std::stop_token& stop);

    HttpClient& m_http;
    McpEndpoint m_endpoint;
    Server m_server;
    QJsonObject m_tool;
    QByteArray m_session;
    bool m_modern{true}; ///< Each request describes itself, without a session.
    int m_id{0};
};

/// Finds the pages in the content of a tool answer: structured data, JSON text, or Markdown.
[[nodiscard]] QList<Citation> pagesOf(const QJsonObject& toolResult);

} // namespace mse
