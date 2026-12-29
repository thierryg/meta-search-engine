/// @file SystemCheck.h
/// Complete verification of the connections, at the start of the program.
#pragma once

#include "core/Services.h"

#include <QHash>
#include <QObject>
#include <QTimer>

#include <thread>
#include <vector>

namespace mse {

/// Verifies each network, engine and group of sources at the same time, and reports the progress.
/// Used from the main thread; the slow parts run in other threads.
class SystemCheck final : public QObject
{
    Q_OBJECT

public:
    enum class Subject { Dns, Files, Torrent, Ed2k, Kad, Tor, I2p, Hyphanet, Assistant, Agent, Sites, ServerLists };
    enum class State {
        Skipped, ///< The user did not enable it.
        Running,
        Ok,
        Partial, ///< Some of the addresses do not answer.
        Failed,
    };
    struct Item
    {
        Subject subject{};
        SourceGroup group{SourceGroup::Web}; ///< For the subject Sites.
        QString id{};   ///< Agent, for this subject.
        QString name{}; ///< Agent or service.
        State state{State::Skipped};
        QString detail{};           ///< Server, version, model...
        std::optional<Error> error{}; ///< With the state Failed.
        int done{0};                ///< Addresses that answered, computers of the network, or percent.
        int total{0};
        qint64 milliseconds{0};
        QStringList problems{}; ///< Sites that do not answer.
    };

    explicit SystemCheck(Services& services, QObject* parent = nullptr);
    ~SystemCheck() override;

    /// Starts every verification. `sites` also contacts each enabled site.
    void start(bool sites = true);
    /// Verifies one network, or one agent, again after a change of the settings. The other lines stay.
    void restart(Subject subject, const QString& agent = {});
    /// Reads the present state of the networks again, without a new verification: a connection can
    /// arrive late, or be lost.
    void refresh();
    /// Interrupts the verifications and waits for their end.
    void close();

    [[nodiscard]] const QList<Item>& items() const { return m_items; }
    [[nodiscard]] bool isRunning() const;
    /// 0 to 100.
    [[nodiscard]] int progress() const;
    void setPatience(std::chrono::seconds patience) { m_patience = patience; }

signals:
    void changed();
    void finished();

private:
    /// Work of one thread, which can publish intermediate states of its line.
    using Publish = std::function<void(const Item&)>;
    using Work = std::function<void(Item item, const Publish& publish, const std::stop_token& stop)>;

    /// Adds a line, or replaces the one at this position.
    void place(Item item, int index);
    void run(Item item, Work work, int index);
    /// Starts the verification of a network at the end of the list, or at the position of its line.
    void verify(Subject subject, int index);
    /// Line of an agent, and whether the agent must be contacted.
    [[nodiscard]] std::pair<Item, bool> agentLine(const Source& agent) const;
    void store(int index, const Item& item);
    void readMonitors();
    void announce();

    Services& m_services;
    QList<Item> m_items;
    QList<int> m_rounds; ///< Verification of each line. A late answer of a previous one is ignored.
    /// Addresses of each line of sites or of lists. Finding them reads every source, so it is done once.
    QHash<int, QList<WatchTarget>> m_targets;
    QTimer m_reading; ///< Groups the answers of the sites, which can be many each second.
    std::vector<std::pair<int, std::jthread>> m_threads; ///< With the position of the line.
    std::chrono::seconds m_patience{120};
    int m_round{0};
    bool m_announced{true};
    bool m_starting{false}; ///< The monitors still show their previous state.
};

} // namespace mse
