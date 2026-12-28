#include "core/Bandwidth.h"

#include <algorithm>
#include <numeric>
#include <thread>

namespace mse {
namespace {

/// Without a chosen speed, the target leaves room for a progressive growth.
constexpr double kGrowth = 1.5;
constexpr double kSlowest = 256.0 * 1024;
/// So that an idle protocol can start.
constexpr qint64 kReserve = 8 * 1024;
constexpr auto kBurst = std::chrono::milliseconds(100);

} // namespace

Smoother::Speeds Smoother::limits(const Speeds& measured, const SmoothingOptions& options)
{
    const auto total = double(std::accumulate(measured.begin(), measured.end(), qint64{0}));
    m_average += (total - m_average) / std::max(1, options.reaction);
    if (!options.enabled) {
        m_target = 0;
        return {};
    }
    m_target = options.speed > 0 ? options.speed : qint64(std::max(kSlowest, m_average * kGrowth));
    // The small demands are satisfied first, and the others share the rest equally.
    std::array<int, kProtocols> order{};
    std::iota(order.begin(), order.end(), 0);
    std::ranges::sort(order, {}, [&measured](int i) { return measured[size_t(i)]; });
    Speeds result{};
    qint64 rest = m_target;
    for (int position = 0; position < kProtocols; ++position) {
        const auto i = size_t(order[size_t(position)]);
        const qint64 share = rest / (kProtocols - position);
        const qint64 demand = measured[i] + measured[i] / 4 + kReserve;
        result[i] = std::max<qint64>(1, position == kProtocols - 1 ? rest : std::min(share, demand));
        rest -= result[i];
    }
    return result;
}

void RateGate::setSpeed(qint64 bytesPerSecond)
{
    const std::lock_guard lock(m_mutex);
    m_speed = bytesPerSecond;
}

void RateGate::pass(qint64 bytes, const std::stop_token& stop)
{
    Clock::time_point turn;
    {
        const std::lock_guard lock(m_mutex);
        if (m_speed <= 0) {
            return;
        }
        const auto now = Clock::now();
        turn = std::max(m_free, now - kBurst);
        m_free = turn + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(bytes) / double(m_speed)));
        turn = m_free;
    }
    while (!stop.stop_requested() && Clock::now() < turn) {
        std::this_thread::sleep_for(std::min<Clock::duration>(turn - Clock::now(), std::chrono::milliseconds(50)));
    }
}

} // namespace mse
