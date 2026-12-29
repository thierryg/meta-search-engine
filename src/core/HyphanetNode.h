/// @file HyphanetNode.h
/// Node of Hyphanet (Freenet) that the program installs, starts and stops.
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

/// Access to the node itself (Adapter pattern), replaced by a fake in the tests.
class HyphanetBackend
{
public:
    struct State
    {
        bool running{false};
        int peers{0}; ///< Connected nodes of the network.
        quint64 received{0}; ///< Bytes.
        quint64 sent{0};

        [[nodiscard]] bool isReady() const { return running && peers > 0; }
    };

    HyphanetBackend() = default;
    HyphanetBackend(const HyphanetBackend&) = delete;
    HyphanetBackend& operator=(const HyphanetBackend&) = delete;
    virtual ~HyphanetBackend() = default;

    /// Starts the node in `directory`, which contains its file freenet.ini. Can be called again
    /// after stop().
    [[nodiscard]] virtual Status start(const QString& directory, quint16 controlPort) = 0;
    /// Must not wait: the interface calls it.
    [[nodiscard]] virtual State state() = 0;
    /// Waits for the end of the node, which saves its data first.
    virtual void stop() = 0;
};

/// Backend that runs the official node, fred, in a Java process. Null when the program was
/// compiled without it.
[[nodiscard]] std::unique_ptr<HyphanetBackend> createHyphanetBackend();

/// Text of freenet.ini with the given lines "name=value". The other lines are kept: the node
/// stores its own there, such as the port that belongs to its identity.
[[nodiscard]] QByteArray mergeNodeConfiguration(const QByteArray& existing, const QStringList& options);

/// Starts the node when it is needed, and gives the local port of its web interface (FProxy).
/// The first connection takes some minutes, because the node must meet the others. Thread-safe.
class HyphanetNode
{
public:
    using State = HyphanetBackend::State;

    /// Lines "name=value" of freenet.ini, read at each start.
    using OptionsProvider = std::function<QStringList()>;

    HyphanetNode(std::unique_ptr<HyphanetBackend> backend, QString directory, OptionsProvider options = {});
    ~HyphanetNode();
    HyphanetNode(const HyphanetNode&) = delete;
    HyphanetNode& operator=(const HyphanetNode&) = delete;

    /// False when the program was compiled without the node.
    [[nodiscard]] bool isAvailable() const { return m_backend != nullptr; }
    [[nodiscard]] Status start();
    /// Starts the node and waits until it knows others. Returns the port of its web interface.
    [[nodiscard]] Result<quint16> port(const std::stop_token& stop = {});
    /// Does not wait, even during a start or a stop.
    [[nodiscard]] State state();
    /// Leaves the network in the background, because this can take some seconds.
    void pause();
    void close();

    /// Limit of time of port().
    void setPatience(std::chrono::milliseconds patience) { m_patience = patience; }

private:
    [[nodiscard]] Status prepare(quint16 webPort, quint16 controlPort) const;
    /// The mutex must be locked.
    void leave();

    std::unique_ptr<HyphanetBackend> m_backend;
    QString m_directory;
    OptionsProvider m_options;
    std::chrono::milliseconds m_patience{180000};
    QMutex m_mutex;
    std::unique_ptr<QLockFile> m_lock;
    quint16 m_port{0}; ///< 0 when the node is stopped.
    bool m_closed{false};
    std::atomic<bool> m_wanted{false}; ///< A start after pause() cancels the stop.
    QThreadPool m_stopping; ///< Last member: it waits for the stop before the others are destroyed.
};

} // namespace mse
