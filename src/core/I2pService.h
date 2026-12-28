/// @file I2pService.h
/// I2P router that runs inside the program.
#pragma once

#include "core/Result.h"

#include <QLockFile>
#include <QMutex>
#include <QStringList>
#include <QThreadPool>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <stop_token>

namespace mse {

/// Access to the router itself (Adapter pattern), replaced by a fake in the tests.
class I2pBackend
{
public:
    struct State
    {
        bool running{false};
        int routers{0}; ///< Known computers of the network.
        int inbound{0}; ///< Tunnels.
        int outbound{0};
        bool ready{false}; ///< The proxy can reach the sites.
        quint64 received{0}; ///< Bytes.
        quint64 sent{0};
    };

    I2pBackend() = default;
    I2pBackend(const I2pBackend&) = delete;
    I2pBackend& operator=(const I2pBackend&) = delete;
    virtual ~I2pBackend() = default;

    /// Can only succeed once in a process. Slow.
    [[nodiscard]] virtual Status start(const QString& directory, const QStringList& options, quint16 proxyPort) = 0;
    [[nodiscard]] virtual State state() = 0;
    virtual void stop() = 0;
};

/// Backend of the integrated router. Null when the program was compiled without it.
[[nodiscard]] std::unique_ptr<I2pBackend> createI2pBackend();

/// Starts the router when it is needed, and gives the local port of its HTTP proxy. The first
/// connection takes some minutes, because the router must meet the others. Thread-safe.
class I2pService
{
public:
    using State = I2pBackend::State;

    /// Lines "name=value" of the options of i2pd, read once at the start.
    using OptionsProvider = std::function<QStringList()>;

    I2pService(std::unique_ptr<I2pBackend> backend, QString directory, OptionsProvider options = {});
    ~I2pService();
    I2pService(const I2pService&) = delete;
    I2pService& operator=(const I2pService&) = delete;

    [[nodiscard]] Status start();
    /// Starts the router and waits until it has tunnels. Returns the port of the proxy.
    [[nodiscard]] Result<quint16> port(const std::stop_token& stop = {});
    [[nodiscard]] State state();
    /// Leaves the network in the background, because this can take some seconds. The router
    /// cannot join it again in the same process: start() then asks for a restart of the program.
    void pause();
    void close();

    /// Limit of time of port().
    void setPatience(std::chrono::milliseconds patience) { m_patience = patience; }

private:
    std::unique_ptr<I2pBackend> m_backend;
    QString m_directory;
    OptionsProvider m_options;
    std::chrono::milliseconds m_patience{120000};
    QMutex m_mutex;
    std::unique_ptr<QLockFile> m_lock;
    quint16 m_port{0}; ///< 0 before the start.
    bool m_closed{false};
    bool m_left{false}; ///< The router was stopped by pause().
    std::atomic<bool> m_wanted{false}; ///< A start after pause() cancels the stop.
    QThreadPool m_stopping; ///< Last member: it waits for the stop before the others are destroyed.
};

} // namespace mse
