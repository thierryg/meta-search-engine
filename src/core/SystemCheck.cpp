#include "core/SystemCheck.h"

#include "core/AgentClient.h"

#include <QCoreApplication>
#include <QPointer>

namespace mse {
namespace {

/// The addresses that were just verified are not contacted again.
constexpr qint64 kFresh = 15 * 60;
/// Delay between two displays of the answers of the sites.
constexpr auto kReadInterval = std::chrono::milliseconds(250);

bool pauseFor(std::chrono::milliseconds duration, const std::stop_token& stop)
{
    const auto end = std::chrono::steady_clock::now() + duration;
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < end) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return !stop.stop_requested();
}

void readEd2k(SystemCheck::Item& item, const Ed2kStatus& now)
{
    const bool kad = item.subject == SystemCheck::Subject::Kad;
    item.detail = kad ? QString() : now.server;
    item.done = kad ? now.kadUsers : now.servers;
    item.total = (kad ? now.kadFirewalled : now.lowId) ? 1 : 0; // The ports are closed.
}

} // namespace

SystemCheck::SystemCheck(Services& services, QObject* parent) : QObject(parent), m_services(services)
{
    connect(&services.agentMonitor(), &AgentMonitor::changed, this, &SystemCheck::readMonitors);
    // One reading for each site would block the interface during a complete verification.
    m_reading.setSingleShot(true);
    m_reading.setInterval(kReadInterval);
    connect(&m_reading, &QTimer::timeout, this, &SystemCheck::readMonitors);
    connect(&services.watcher(), &SourceWatcher::changed, this, [this] {
        if (!m_announced && !m_starting && !m_reading.isActive()) {
            m_reading.start();
        }
    });
    connect(&services.watcher(), &SourceWatcher::finished, this, &SystemCheck::readMonitors);
}

SystemCheck::~SystemCheck()
{
    close();
}

void SystemCheck::close()
{
    m_rounds.clear();
    m_reading.stop();
    for (auto& [index, thread] : m_threads) {
        thread.request_stop();
    }
    m_threads.clear();
}

void SystemCheck::place(Item item, int index)
{
    if (index == m_items.size()) {
        m_items.append(std::move(item));
        m_rounds.append(0);
    } else {
        m_items[index] = std::move(item);
    }
    m_rounds[index] = ++m_round;
}

void SystemCheck::run(Item item, Work work, int index)
{
    item.state = State::Running;
    place(item, index);
    const Publish publish = [guard = QPointer(this), index, round = m_round, begin = std::chrono::steady_clock::now()](Item state) {
        state.milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
        QMetaObject::invokeMethod(QCoreApplication::instance(), [guard, index, round, state] {
            if (guard && guard->m_rounds.value(index) == round) {
                guard->store(index, state);
            }
        }, Qt::QueuedConnection);
    };
    m_threads.emplace_back(index, std::jthread([item, work = std::move(work), publish](const std::stop_token& stop) { work(item, publish, stop); }));
}

void SystemCheck::store(int index, const Item& item)
{
    m_items[index] = item;
    announce();
}

void SystemCheck::announce()
{
    emit changed();
    if (!isRunning() && !std::exchange(m_announced, true)) {
        emit finished();
    }
}

bool SystemCheck::isRunning() const
{
    return std::ranges::any_of(m_items, [](const Item& item) { return item.state == State::Running; });
}

int SystemCheck::progress() const
{
    if (m_items.isEmpty()) {
        return 100;
    }
    double done = 0;
    for (const auto& item : m_items) {
        done += item.state != State::Running ? 1.0 : item.total > 0 ? std::min(1.0, double(item.done) / item.total) : 0.0;
    }
    return int(done * 100 / double(m_items.size()));
}

void SystemCheck::verify(Subject subject, int index)
{
    const Settings settings = m_services.settings();
    const auto fail = [](Item item, const Error& error) {
        item.state = State::Failed;
        item.error = error;
        return item;
    };
    // The connection of some networks has a progress.
    const auto connection = [fail](std::function<Status(const std::stop_token&)> wait, std::function<void(Item&)> read) -> Work {
        return [fail, wait = std::move(wait), read = std::move(read)](Item item, const Publish& publish, const std::stop_token& stop) {
            std::jthread reader([&](const std::stop_token& ended) {
                while (pauseFor(std::chrono::milliseconds(500), ended)) {
                    Item now = item;
                    read(now);
                    publish(now);
                }
            });
            const auto ready = wait(stop);
            reader.request_stop();
            reader.join();
            read(item);
            item.state = State::Ok;
            publish(ready ? item : fail(item, ready.error()));
        };
    };
    const auto status = [](const auto& result) { return result ? Status{} : Status(std::unexpected(result.error())); };

    if ((subject == Subject::Ed2k || subject == Subject::Kad) && m_services.isAllowed(SourceGroup::Emule) &&
        (subject == Subject::Kad ? settings.ed2kKad : settings.ed2kServers)) {
        // Both networks share one engine, but each one has its line.
        run(Item{.subject = subject}, [this, fail, kad = subject == Subject::Kad](Item item, const Publish& publish, const std::stop_token& stop) {
            if (const auto started = m_services.downloads().connectEd2k(stop); !started) {
                publish(fail(item, started.error()));
                return;
            }
            const auto limit = std::chrono::steady_clock::now() + m_patience;
            auto retry = std::chrono::steady_clock::now() + std::chrono::seconds(15);
            do {
                if (std::chrono::steady_clock::now() > retry) { // For example, the contacts of Kad could not be downloaded.
                    static_cast<void>(m_services.downloads().connectEd2k(stop));
                    retry = std::chrono::steady_clock::now() + std::chrono::seconds(15);
                }
                const Ed2kStatus now = m_services.downloads().ed2k().status();
                if (kad ? now.kadConnected : now.connected) {
                    item.state = State::Ok;
                    readEd2k(item, now);
                    publish(item);
                    return;
                }
            } while (std::chrono::steady_clock::now() < limit && pauseFor(std::chrono::milliseconds(300), stop));
            publish(fail(item, {ErrorCode::Timeout, QStringLiteral("No connection yet. The program continues to try")}));
        }, index);
    } else if (subject == Subject::Tor && (settings.torEnabled || settings.torForEverything)) {
        run(Item{.subject = subject, .total = 100},
            connection([this, status](const std::stop_token& stop) { return status(m_services.tor().port(stop)); },
                       [this](Item& item) { item.done = m_services.tor().state().progress; }), index);
    } else if (subject == Subject::I2p && m_services.isAllowed(SourceGroup::I2p)) {
        run(Item{.subject = subject},
            connection([this, status](const std::stop_token& stop) { return status(m_services.i2p().port(stop)); },
                       [this](Item& item) { item.done = m_services.i2p().state().routers; }), index);
    } else if (subject == Subject::Hyphanet && m_services.isAllowed(SourceGroup::Hyphanet)) {
        run(Item{.subject = subject}, [this, fail](Item item, const Publish& publish, const std::stop_token& stop) {
            const auto version = m_services.checkHyphanet(stop);
            item.state = State::Ok;
            item.detail = version.value_or(QString());
            publish(version ? item : fail(item, version.error()));
        }, index);
    } else {
        place(Item{.subject = subject}, index);
    }
}

std::pair<SystemCheck::Item, bool> SystemCheck::agentLine(const Source& agent) const
{
    const bool used = agent.enabled && (m_services.settings().agentsEnabled || agent.isLocal());
    return {Item{.subject = Subject::Agent, .group = SourceGroup::Ai, .id = agent.id, .name = agent.name, .state = used ? State::Running : State::Skipped}, used};
}

void SystemCheck::restart(Subject subject, const QString& agent)
{
    const auto it = std::ranges::find_if(m_items, [&](const Item& item) { return item.subject == subject && item.id == agent; });
    if (it == m_items.end()) {
        return;
    }
    const int index = int(it - m_items.begin());
    for (auto& [line, thread] : m_threads) {
        if (line == index) {
            thread.request_stop();
        }
    }
    m_announced = false;
    if (subject == Subject::Agent) {
        const Source* source = m_services.sources().find(agent);
        const auto [item, used] = source ? agentLine(*source) : std::pair(Item{.subject = subject, .id = agent, .name = it->name}, false);
        place(item, index);
        if (used) {
            m_starting = true; // The monitor still shows the previous state.
            m_services.agentMonitor().check({*source});
            m_starting = false;
        }
    } else {
        verify(subject, index);
    }
    readMonitors();
}

void SystemCheck::refresh()
{
    bool different = false;
    for (auto& item : m_items) {
        if (item.state == State::Skipped || item.state == State::Running) {
            continue;
        }
        bool connected = false;
        Item now = item;
        if (item.subject == Subject::Ed2k || item.subject == Subject::Kad) {
            const Ed2kStatus status = m_services.downloads().ed2k().status();
            connected = item.subject == Subject::Kad ? status.kadConnected : status.connected;
            readEd2k(now, status);
        } else if (item.subject == Subject::Tor) {
            const auto tor = m_services.tor().state();
            connected = tor.running && tor.progress == 100;
            now.done = tor.progress;
        } else if (item.subject == Subject::I2p) {
            const auto i2p = m_services.i2p().state();
            connected = i2p.ready;
            now.done = i2p.routers;
        } else if (item.subject == Subject::Hyphanet && m_services.usesHyphanetNode()) {
            connected = m_services.hyphanet().state().isReady();
        } else {
            continue;
        }
        if (connected) {
            now.state = State::Ok;
            now.error.reset();
        } else if (item.state == State::Ok) {
            now = item;
            now.state = State::Failed;
            now.error = Error{ErrorCode::Network, QStringLiteral("The connection was lost. The program continues to try")};
        } else {
            continue; // The first error says more.
        }
        different = different || now.state != item.state || now.done != item.done || now.detail != item.detail;
        item = now;
    }
    if (different) {
        emit changed();
    }
}

void SystemCheck::start(bool sites)
{
    close();
    m_items.clear();
    m_targets.clear();
    m_announced = false;
    const Settings settings = m_services.settings();
    const auto add = [this](const Item& item) { place(item, int(m_items.size())); };

    add(Item{.subject = Subject::Dns, .state = State::Ok, .detail = settings.torForEverything ? QStringLiteral("Tor") : settings.dns});
    add(Item{.subject = Subject::Files, .state = State::Ok});
    add(settings.torForEverything ? Item{.subject = Subject::Torrent}
                                  : Item{.subject = Subject::Torrent, .state = State::Ok, .done = m_services.downloads().torrents().port()});
    for (const auto subject : {Subject::Ed2k, Subject::Kad, Subject::Tor, Subject::I2p, Subject::Hyphanet}) {
        verify(subject, int(m_items.size()));
    }

    const QString model = m_services.assistantModel();
    add(Item{.subject = Subject::Assistant, .state = model.isEmpty() ? State::Skipped : State::Ok, .detail = model});
    QList<Source> agents;
    for (const auto& source : m_services.sources().sources()) {
        if (source.kind == SourceKind::Agent && (source.enabled || abilitiesOf(source).search)) {
            const auto [item, used] = agentLine(source);
            add(item);
            if (used) {
                agents.append(source);
            }
        }
    }

    QList<WatchTarget> targets;
    if (sites) {
        const auto stale = [this](const WatchTarget& target) {
            const QDateTime checked = m_services.watcher().record(target.id).checked;
            return !checked.isValid() || checked.secsTo(QDateTime::currentDateTime()) > kFresh;
        };
        for (const auto group : allGroups()) {
            const auto known = m_services.watchedSites(true, group);
            if (!known.isEmpty()) {
                m_targets.insert(int(m_items.size()), known);
                add(Item{.subject = Subject::Sites, .group = group, .state = State::Running, .total = int(known.size())});
                std::ranges::copy_if(known, std::back_inserter(targets), stale);
            }
        }
        const auto lists = m_services.watchedServerLists(true);
        if (settings.ed2kEnabled && settings.ed2kServers && !lists.isEmpty()) {
            m_targets.insert(int(m_items.size()), lists);
            add(Item{.subject = Subject::ServerLists, .state = State::Running, .total = int(lists.size())});
            std::ranges::copy_if(lists, std::back_inserter(targets), stale);
        }
    }
    m_starting = true;
    m_services.agentMonitor().check(agents);
    m_services.watcher().check(targets);
    m_starting = false;
    readMonitors();
}

void SystemCheck::readMonitors()
{
    if (m_announced || m_starting) {
        return;
    }
    const bool watching = m_services.watcher().isRunning();
    for (int index = 0; index < m_items.size(); ++index) {
        auto& item = m_items[index];
        if (item.state != State::Running) {
            continue;
        }
        if (item.subject == Subject::Agent) {
            const auto known = m_services.agentMonitor().state(item.id);
            item.detail = known.detail;
            if (known.phase == AgentMonitor::Phase::Connected) {
                item.state = State::Ok;
            } else if (known.phase == AgentMonitor::Phase::NeedsKey || known.phase == AgentMonitor::Phase::Failed) {
                item.state = State::Failed;
                item.error = Error{known.phase == AgentMonitor::Phase::NeedsKey ? ErrorCode::Auth : ErrorCode::Network, known.detail};
            }
        } else if (item.subject == Subject::Sites || item.subject == Subject::ServerLists) {
            const auto targets = m_targets.value(index);
            item.done = 0;
            item.problems.clear();
            int answered = 0;
            for (const auto& target : targets) {
                const auto record = m_services.watcher().record(target.id);
                const bool fresh = record.checked.isValid() && record.checked.secsTo(QDateTime::currentDateTime()) <= kFresh;
                answered += fresh ? 1 : 0;
                if (record.state == WatchState::Active || record.state == WatchState::Moved) {
                    item.done += fresh ? 1 : 0;
                } else if (fresh) {
                    item.problems.append(target.name + (record.detail.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(record.detail)));
                }
            }
            item.total = int(targets.size());
            if (!watching || answered >= item.total) {
                item.state = item.done == item.total ? State::Ok : item.done > 0 ? State::Partial : State::Failed;
            }
        }
    }
    announce();
}

} // namespace mse
