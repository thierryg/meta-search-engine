/// @file AgentMonitor.h
/// State of the connections to the AI agents.
#pragma once

#include "core/AgentClient.h"

#include <QHash>
#include <QObject>
#include <QThreadPool>

#include <functional>

namespace mse {

/// Verifies the agents in other threads and remembers the outcomes (Observer pattern, with the
/// signals of Qt). Used from the main thread.
class AgentMonitor final : public QObject
{
    Q_OBJECT

public:
    enum class Phase { Unknown, Checking, Connected, NeedsKey, Failed };
    struct State
    {
        Phase phase{Phase::Unknown};
        QString detail; ///< Version, model or error.
        QStringList models;
    };
    using Check = std::function<Result<AgentClient::Check>(const Source& agent, std::stop_token stop)>;

    explicit AgentMonitor(Check check, QObject* parent = nullptr);
    ~AgentMonitor() override;

    [[nodiscard]] State state(const QString& agent) const { return m_states.value(agent); }
    void check(const QList<Source>& agents);
    void forget(const QString& agent);
    /// Interrupts the verifications and waits for their end.
    void close();

signals:
    void changed();

private:
    Check m_check;
    std::stop_source m_stop;
    QThreadPool m_pool;
    QHash<QString, State> m_states;
};

} // namespace mse
