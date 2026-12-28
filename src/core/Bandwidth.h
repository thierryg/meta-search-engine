/// @file Bandwidth.h
/// Smoothing of the bandwidth: a steady speed, without peaks, shared by every download.
#pragma once

#include <QtGlobal>

#include <algorithm>
#include <array>
#include <chrono>
#include <mutex>
#include <stop_token>

namespace mse {

/// Smoothing of one direction.
struct SmoothingOptions
{
    bool enabled{false};
    qint64 speed{0};  ///< Bytes per second for the whole program; 0 to follow the average speed.
    int reaction{5};  ///< Seconds. A higher value gives a steadier speed that grows more slowly.
};

/// The most restrictive of two limits, where 0 means no limit.
[[nodiscard]] constexpr qint64 strictest(qint64 a, qint64 b)
{
    return a <= 0 ? b : b <= 0 ? a : std::min(a, b);
}

/// Computes once per second the limit of each protocol, in the order of the type Protocol. The
/// limits always add up to the target, and what a protocol does not use goes to the others.
class Smoother
{
public:
    static constexpr int kProtocols = 3;
    using Speeds = std::array<qint64, kProtocols>; ///< Bytes per second.

    /// The limits are 0, which means none, when the smoothing is disabled.
    [[nodiscard]] Speeds limits(const Speeds& measured, const SmoothingOptions& options);
    [[nodiscard]] qint64 target() const { return m_target; }

private:
    double m_average{0};
    qint64 m_target{0};
};

/// Gate that lets the bytes pass at a constant speed (token bucket). The accepted burst is a tenth
/// of a second. Thread-safe.
class RateGate
{
public:
    /// 0 opens the gate.
    void setSpeed(qint64 bytesPerSecond);
    /// Waits for the turn of these bytes. Returns early after a cancellation.
    void pass(qint64 bytes, const std::stop_token& stop);

private:
    using Clock = std::chrono::steady_clock;

    std::mutex m_mutex;
    qint64 m_speed{0};
    Clock::time_point m_free{}; ///< Moment when everything accepted so far has passed.
};

} // namespace mse
