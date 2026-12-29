#include "core/TrafficMeter.h"

#include <linux/tcp.h> // It has the counters of bytes, unlike netinet/tcp.h.
#include <netinet/in.h>
#include <sys/socket.h>

namespace mse {
namespace {

constexpr qsizetype kMaxJournal = 1000;

} // namespace

QString channelId(Channel channel)
{
    static const std::array<const char*, kChannels> names{"https", "http", "tor", "i2p", "gemini", "gopher", "local", "torrent", "dht", "ed2k", "hyphanet"};
    return QLatin1String(names[size_t(channel)]);
}

void TrafficMeter::connected(Channel channel)
{
    const QMutexLocker lock(&m_mutex);
    ++m_counts[size_t(channel)].connections;
}

void TrafficMeter::update(Channel channel, int socket, Reading& last)
{
    tcp_info info{};
    socklen_t size = sizeof info;
    if (::getsockopt(socket, IPPROTO_TCP, TCP_INFO, &info, &size) != 0) {
        return;
    }
    const Reading now{info.tcpi_bytes_received, info.tcpi_bytes_acked, info.tcpi_segs_in, info.tcpi_segs_out};
    const auto since = [](quint64 value, quint64 before) { return value > before ? value - before : 0; };
    if (countsItself(channel)) {
        last = now;
        return;
    }
    const QMutexLocker lock(&m_mutex);
    auto& count = m_counts[size_t(channel)];
    count.received += since(now.received, last.received);
    count.sent += since(now.sent, last.sent);
    count.packetsIn += since(now.packetsIn, last.packetsIn);
    count.packetsOut += since(now.packetsOut, last.packetsOut);
    count.packets = true;
    last = now;
}

void TrafficMeter::set(Channel channel, const TrafficCount& count)
{
    const QMutexLocker lock(&m_mutex);
    auto& known = m_counts[size_t(channel)];
    const quint64 connections = known.connections;
    known = count;
    known.connections = connections;
}

void TrafficMeter::add(TrafficEntry entry)
{
    const QMutexLocker lock(&m_mutex);
    m_journal.prepend(std::move(entry));
    if (m_journal.size() > kMaxJournal) {
        m_journal.removeLast();
    }
}

TrafficCount TrafficMeter::count(Channel channel) const
{
    const QMutexLocker lock(&m_mutex);
    return m_counts[size_t(channel)];
}

QList<TrafficEntry> TrafficMeter::journal() const
{
    const QMutexLocker lock(&m_mutex);
    return m_journal;
}

void TrafficMeter::clearJournal()
{
    const QMutexLocker lock(&m_mutex);
    m_journal.clear();
}

} // namespace mse
