/// @file AgentClient.h
/// Access to the AI agents of the Internet and of the local network, whatever their protocol is.
#pragma once

#include "core/Http.h"
#include "core/LanguageModel.h"
#include "core/SecretStore.h"
#include "core/Source.h"

#include <memory>

namespace mse {

/// What an agent can do in this program.
struct AgentAbilities
{
    bool search{false};  ///< Has a real web search, so it can be a source.
    bool answers{false}; ///< Follows instructions, so it can be the model of the assistant.
};

/// Translation of the questions for one programming interface (Strategy pattern). The objects
/// have no state.
class AgentProtocol
{
public:
    AgentProtocol() = default;
    AgentProtocol(const AgentProtocol&) = delete;
    AgentProtocol& operator=(const AgentProtocol&) = delete;
    virtual ~AgentProtocol() = default;

    [[nodiscard]] virtual AgentAbilities abilities() const = 0;
    /// Path added to the address of the agent, for a question.
    [[nodiscard]] virtual QString path() const = 0;
    /// Path that lists the models, without cost. Empty when there is none.
    [[nodiscard]] virtual QString modelsPath() const = 0;
    /// Names of the headers that contain the key and the options.
    [[nodiscard]] virtual QMap<QByteArray, QByteArray> headers(const QByteArray& key) const;
    [[nodiscard]] virtual QJsonObject body(const QString& model, const ModelRequest& request) const = 0;
    [[nodiscard]] virtual Result<ModelAnswer> read(const QJsonObject& answer) const = 0;
    /// Next question when the agent paused in the middle of its work. Empty at the end.
    [[nodiscard]] virtual QJsonObject resume(const QJsonObject& body, const QJsonObject& answer) const;
};

/// Null for an unknown name. The names are "claude", "responses", "gemini", "mistral",
/// "perplexity" and "chat"; "mcp" has its own client.
[[nodiscard]] const AgentProtocol* findProtocol(const QString& name);
/// The value of `options.protocol` of a source is known.
[[nodiscard]] bool isAgentProtocol(const QString& name);
[[nodiscard]] AgentAbilities abilitiesOf(const Source& agent);
[[nodiscard]] QString modelOf(const Source& agent);

/// Sends the questions. Thread-safe.
class AgentClient
{
public:
    explicit AgentClient(HttpClient& http) : m_http(http) {}

    [[nodiscard]] Result<ModelAnswer> ask(const Source& agent, const Credentials& credentials, const ModelRequest& request,
                                          std::stop_token stop = {}) const;

    struct Check
    {
        QString summary;    ///< For example the version of the protocol and the search tool.
        QStringList models; ///< Models that this key can use.
        bool verified{true}; ///< False when the agent offers no free way to test the key.
    };
    /// Verifies the connection and the key, without a paid request.
    [[nodiscard]] Result<Check> check(const Source& agent, const Credentials& credentials, std::stop_token stop = {}) const;

private:
    HttpClient& m_http;
};

/// Counts the questions of each agent, in a file, because the agents are paid by the user.
/// Thread-safe.
class AgentLedger
{
public:
    struct Usage
    {
        int requests{0};
        qint64 inputTokens{0};
        qint64 outputTokens{0};
    };

    explicit AgentLedger(QString file);

    /// Usage of the current month.
    [[nodiscard]] Usage usage(const QString& agent) const;
    /// Counts one more question, or refuses it when the monthly limit is reached (0: no limit).
    [[nodiscard]] Status reserve(const QString& agent, int monthlyLimit);
    void record(const QString& agent, const ModelAnswer& answer);

private:
    void save() const;

    QString m_file;
    mutable QMutex m_mutex;
    QJsonObject m_months;
};

} // namespace mse
