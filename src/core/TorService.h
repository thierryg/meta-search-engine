/// @file TorService.h
/// Tor client that runs inside the program.
#pragma once

#include "core/Result.h"

#include <QLockFile>
#include <QMutex>
#include <QString>

#include <functional>
#include <memory>
#include <stop_token>

namespace mse {

/// Access to Tor itself (Adapter pattern), replaced by a mock in the tests.
class TorBackend
{
public:
    TorBackend() = default;
    TorBackend(const TorBackend&) = delete;
    TorBackend& operator=(const TorBackend&) = delete;
    virtual ~TorBackend() = default;

    /// Starts Tor with a configuration file. Returns the socket of its control protocol, or -1.
    /// Can only succeed once in a process.
    [[nodiscard]] virtual int start(const QString& configuration) = 0;
    /// Waits for the end of Tor, after the socket was closed.
    virtual void join() = 0;
};

/// Backend of the integrated Tor. Null when the program was compiled without it.
[[nodiscard]] std::unique_ptr<TorBackend> createTorBackend();

/// Starts Tor when it is needed, and tells on which local port it accepts the connections.
/// Tor keeps its state in `directory`, so that the next connections are faster.
/// Thread-safe.
class TorService
{
public:
    struct State
    {
        bool running{false};
        int progress{0}; ///< Percentage of the connection to the network.
        QString summary; ///< Current step, in the words of Tor.
    };

    /// Lines of the file torrc that the user chooses.
    using OptionsProvider = std::function<QStringList()>;

    TorService(std::unique_ptr<TorBackend> backend, QString directory, OptionsProvider options = {});
    ~TorService();
    TorService(const TorService&) = delete;
    TorService& operator=(const TorService&) = delete;

    /// Starts Tor, or opens its connections again. Returns immediately.
    [[nodiscard]] Status start();
    /// Closes the connections. Tor stays ready for start().
    void pause();
    /// Starts Tor and waits until it is connected. Returns the port of the SOCKS proxy.
    [[nodiscard]] Result<quint16> port(const std::stop_token& stop = {});
    [[nodiscard]] State state();
    /// Bytes received and sent on the network. Zero while Tor does not run.
    [[nodiscard]] QPair<quint64, quint64> traffic();
    /// The next connections use other circuits, so another exit address.
    [[nodiscard]] Status renewCircuits();
    /// Reads the options again, when Tor already runs.
    void applyOptions();
    void close();

    /// Limit of time of port().
    void setPatience(std::chrono::milliseconds patience) { m_patience = patience; }

private:
    /// Sends a command of the control protocol. Returns the lines of the answer.
    [[nodiscard]] Result<QByteArray> ask(const QByteArray& command);
    [[nodiscard]] State readState();
    /// Writes the file torrc. Returns false when nothing changed.
    [[nodiscard]] Result<bool> writeConfiguration();

    std::unique_ptr<TorBackend> m_backend;
    QString m_directory;
    OptionsProvider m_options;
    QByteArray m_configuration;
    std::chrono::milliseconds m_patience{90000};
    QMutex m_mutex; ///< The control protocol has one question at a time.
    std::unique_ptr<QLockFile> m_lock;
    int m_control{-1};
    bool m_paused{false};
    bool m_closed{false};
};

} // namespace mse
