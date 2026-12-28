#include "core/AgentMonitor.h"

namespace mse {

AgentMonitor::AgentMonitor(Check check, QObject* parent) : QObject(parent), m_check(std::move(check))
{
    m_pool.setMaxThreadCount(6);
}

AgentMonitor::~AgentMonitor()
{
    close();
}

void AgentMonitor::close()
{
    m_stop.request_stop();
    m_pool.waitForDone();
}

void AgentMonitor::check(const QList<Source>& agents)
{
    for (const auto& agent : agents) {
        if (m_stop.stop_requested() || state(agent.id).phase == Phase::Checking) {
            continue;
        }
        m_states[agent.id] = {Phase::Checking, {}, {}};
        m_pool.start([this, agent, stop = m_stop.get_token()] {
            auto outcome = m_check(agent, stop);
            QMetaObject::invokeMethod(this, [this, id = agent.id, outcome = std::move(outcome)] {
                if (outcome) {
                    m_states[id] = {Phase::Connected, outcome->summary, outcome->models};
                } else {
                    m_states[id] = {outcome.error().code == ErrorCode::Auth ? Phase::NeedsKey : Phase::Failed, outcome.error().message, {}};
                }
                emit changed();
            }, Qt::QueuedConnection);
        });
    }
    emit changed();
}

void AgentMonitor::forget(const QString& agent)
{
    m_states.remove(agent);
    emit changed();
}

} // namespace mse
