/// @file TrafficMeter.h
/// What the program sends and receives, for each protocol.
#pragma once

#include <QDateTime>
#include <QList>
#include <QMutex>
#include <QString>

#include <array>

namespace mse {

enum class Channel { Https, Http, Tor, I2p, Gemini, Gopher, Local, Torrent, Dht, Ed2k, Hyphanet };
constexpr int kChannels = int(Channel::Hyphanet) + 1;

[[nodiscard]] QString channelId(Channel channel);

struct TrafficCount
{
    quint64 received{0}; ///< Bytes, with the encryption when `packets` is true.
    quint64 sent{0};
    quint64 packetsIn{0};
    quint64 packetsOut{0};
    quint64 connections{0};
    bool packets{false}; ///< The packets are known. The engines of other projects do not always count them.
};

/// One request, for the journal. The address is not kept: only the host.
struct TrafficEntry
{
    QDateTime date;
    Channel channel{Channel::Https};
    QString host;
    QString outcome; ///< "200", or the reason of the failure.
    quint64 received{0};
    quint64 sent{0};
    qint64 milliseconds{0};
    bool failed{false};
};

/// True for the networks whose engine counts the traffic on the Internet. The sockets of the program
/// only reach the local proxy of this engine.
[[nodiscard]] constexpr bool countsItself(Channel channel) { return channel == Channel::Tor || channel == Channel::I2p || channel >= Channel::Torrent; }

/// The kernel counts the packets and the bytes of each TCP connection of the program, so no
/// privilege is needed and nothing is captured. Everything stays in memory. Thread-safe.
class TrafficMeter
{
public:
    /// What was already counted for one socket.
    struct Reading
    {
        quint64 received{0}, sent{0}, packetsIn{0}, packetsOut{0};
    };

    void connected(Channel channel);
    /// Adds what a socket carried since the last call.
    void update(Channel channel, int socket, Reading& last);
    /// Sets the totals of an engine that counts itself. The number of connections is kept.
    void set(Channel channel, const TrafficCount& count);
    void add(TrafficEntry entry);

    [[nodiscard]] TrafficCount count(Channel channel) const;
    [[nodiscard]] QList<TrafficEntry> journal() const; ///< The most recent first.
    void clearJournal();

private:
    mutable QMutex m_mutex;
    std::array<TrafficCount, kChannels> m_counts{};
    QList<TrafficEntry> m_journal;
};

} // namespace mse
