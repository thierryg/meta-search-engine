/// @file FcpClient.h
/// Client of FCP version 2, the protocol that the node of Hyphanet offers to the local programs.
#pragma once

#include "core/Result.h"

#include <QByteArray>
#include <QHash>
#include <QList>

#include <chrono>
#include <stop_token>

namespace mse {

/// One message: a name, then lines "Field=value", then "EndMessage". Some answers of the node
/// end with "Data" instead, followed by DataLength bytes.
struct FcpMessage
{
    QByteArray name;
    QHash<QByteArray, QByteArray> fields;
    QByteArray data;

    [[nodiscard]] QByteArray toBytes() const;
    /// Takes the first complete message out of `buffer`. Empty name when more bytes are needed.
    [[nodiscard]] static Result<FcpMessage> take(QByteArray& buffer);
};

/// State of the node, as FCP gives it.
struct FcpNodeState
{
    int peers{0}; ///< Connected nodes that carry requests: the seed nodes do not.
    quint64 received{0}; ///< Bytes, since the start of the node.
    quint64 sent{0};
};

/// One persistent connection. The functions wait for the answer, at most during the time limit.
/// After an error the connection is closed, and open() can be called again. Not thread-safe.
class FcpClient
{
public:
    explicit FcpClient(std::chrono::milliseconds timeout = std::chrono::seconds(5)) : m_timeout(timeout) {}
    ~FcpClient() { close(); }
    FcpClient(const FcpClient&) = delete;
    FcpClient& operator=(const FcpClient&) = delete;

    /// Connects to 127.0.0.1 and exchanges the greetings. Returns the version of the node.
    [[nodiscard]] Result<QString> open(quint16 port, const std::stop_token& stop = {});
    [[nodiscard]] bool isOpen() const { return m_socket >= 0; }
    [[nodiscard]] Result<FcpNodeState> state(const std::stop_token& stop = {});
    void close();

private:
    using Limit = std::chrono::steady_clock::time_point;

    /// Sends a message and returns the answers until the one named `last`, included.
    [[nodiscard]] Result<QList<FcpMessage>> ask(const FcpMessage& message, const QByteArray& last, const std::stop_token& stop);
    [[nodiscard]] Status wait(short events, Limit limit, const std::stop_token& stop) const;

    std::chrono::milliseconds m_timeout;
    int m_socket{-1};
    QByteArray m_buffer;
};

} // namespace mse
