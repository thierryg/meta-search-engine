#include "core/FcpClient.h"

#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>

namespace mse {
namespace {

/// Another program could answer on this port: its text must not fill the memory.
constexpr qsizetype kMaxHeader = 256 * 1024;
constexpr qsizetype kMaxData = 32 * 1024 * 1024;

} // namespace

QByteArray FcpMessage::toBytes() const
{
    QByteArray text = name + '\n';
    for (auto it = fields.cbegin(); it != fields.cend(); ++it) {
        text += it.key() + '=' + it.value() + '\n';
    }
    return text + "EndMessage\n";
}

Result<FcpMessage> FcpMessage::take(QByteArray& buffer)
{
    FcpMessage message;
    qsizetype position = 0;
    while (true) {
        const qsizetype end = buffer.indexOf('\n', position);
        if (end > kMaxHeader || (end < 0 && buffer.size() > kMaxHeader)) {
            return fail(ErrorCode::Format, QStringLiteral("The Hyphanet node sent a message that is too long"));
        }
        if (end < 0) {
            return FcpMessage{};
        }
        const QByteArray line = buffer.mid(position, end - position).trimmed();
        position = end + 1;
        if (message.name.isEmpty()) {
            message.name = line; // The empty lines between two messages are ignored.
        } else if (const qsizetype equal = line.indexOf('='); equal > 0) {
            message.fields.insert(line.left(equal), line.mid(equal + 1));
        } else if (line == "Data") {
            bool valid = false;
            const qsizetype size = message.fields.value("DataLength").toLongLong(&valid);
            if (!valid || size < 0 || size > kMaxData) {
                return fail(ErrorCode::Format, QStringLiteral("The Hyphanet node sent a message of an invalid size"));
            }
            if (buffer.size() - position < size) {
                return FcpMessage{};
            }
            message.data = buffer.mid(position, size);
            position += size;
            break;
        } else if (line.startsWith("End")) {
            break;
        } else {
            return fail(ErrorCode::Format, QStringLiteral("The program at the port of the Hyphanet node does not use FCP"));
        }
    }
    buffer.remove(0, position);
    return message;
}

void FcpClient::close()
{
    if (m_socket >= 0) {
        ::close(m_socket);
    }
    m_socket = -1;
    m_buffer.clear();
}

Status FcpClient::wait(short events, Limit limit, const std::stop_token& stop) const
{
    while (true) {
        if (stop.stop_requested()) {
            return fail(ErrorCode::Cancelled, QStringLiteral("Cancelled"));
        }
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(limit - std::chrono::steady_clock::now()).count();
        if (left <= 0) {
            return fail(ErrorCode::Timeout, QStringLiteral("The Hyphanet node does not answer"));
        }
        pollfd entry{m_socket, events, 0};
        const int ready = ::poll(&entry, 1, int(std::min<long long>(left, 100))); // Short, for the cancellation.
        if (ready > 0) {
            return {};
        }
        if (ready < 0 && errno != EINTR) {
            return fail(ErrorCode::Network, QStringLiteral("The connection to the Hyphanet node was lost"));
        }
    }
}

Result<QString> FcpClient::open(quint16 port, const std::stop_token& stop)
{
    close();
    const auto refused = [this]() -> Result<QString> {
        close();
        return fail(ErrorCode::Unavailable, QStringLiteral("The Hyphanet node is not ready"));
    };
    m_socket = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    if (m_socket < 0 || (::connect(m_socket, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0 && errno != EINPROGRESS)) {
        return refused();
    }
    if (const auto connected = wait(POLLOUT, std::chrono::steady_clock::now() + m_timeout, stop); !connected) {
        close();
        return std::unexpected(connected.error());
    }
    int problem = 0;
    socklen_t size = sizeof problem;
    if (::getsockopt(m_socket, SOL_SOCKET, SO_ERROR, &problem, &size) != 0 || problem != 0) {
        return refused();
    }
    // The node closes the connection of a second client that has the same name.
    const QByteArray name = "meta-search-engine-" + QByteArray::number(::getpid());
    const auto hello = ask({"ClientHello", {{"Name", name}, {"ExpectedVersion", "2.0"}}, {}}, "NodeHello", stop);
    if (!hello) {
        return std::unexpected(hello.error());
    }
    return QString::fromUtf8(hello->last().fields.value("Version"));
}

Result<QList<FcpMessage>> FcpClient::ask(const FcpMessage& message, const QByteArray& last, const std::stop_token& stop)
{
    const auto failed = [this](const Error& error) -> Result<QList<FcpMessage>> {
        close(); // Else a late answer would be taken for the one of the next question.
        return std::unexpected(error);
    };
    if (!isOpen()) {
        return fail(ErrorCode::Unavailable, QStringLiteral("The Hyphanet node is not ready"));
    }
    const Error lost{ErrorCode::Network, QStringLiteral("The connection to the Hyphanet node was lost")};
    const Limit limit = std::chrono::steady_clock::now() + m_timeout;
    for (QByteArray rest = message.toBytes(); !rest.isEmpty();) {
        if (const auto ready = wait(POLLOUT, limit, stop); !ready) {
            return failed(ready.error());
        }
        const auto sent = ::send(m_socket, rest.constData(), size_t(rest.size()), MSG_NOSIGNAL);
        if (sent < 0 && errno != EAGAIN && errno != EINTR) {
            return failed(lost);
        }
        rest.remove(0, std::max<qsizetype>(0, sent));
    }
    QList<FcpMessage> answers;
    while (true) {
        auto next = FcpMessage::take(m_buffer);
        if (!next) {
            return failed(next.error());
        }
        if (next->name == "ProtocolError") {
            return failed({ErrorCode::Unavailable, QStringLiteral("The Hyphanet node refused a request: %1").arg(QString::fromUtf8(next->fields.value("CodeDescription")))});
        }
        if (!next->name.isEmpty()) {
            const bool complete = next->name == last;
            answers.append(std::move(*next));
            if (complete) {
                return answers;
            }
            continue;
        }
        if (const auto ready = wait(POLLIN, limit, stop); !ready) {
            return failed(ready.error());
        }
        char bytes[16384];
        const auto count = ::recv(m_socket, bytes, sizeof bytes, 0);
        if (count == 0 || (count < 0 && errno != EAGAIN && errno != EINTR)) {
            return failed(lost);
        }
        m_buffer.append(bytes, std::max<qsizetype>(0, count));
    }
}

Result<FcpNodeState> FcpClient::state(const std::stop_token& stop)
{
    const auto peers = ask({"ListPeers", {{"WithVolatile", "true"}}, {}}, "EndListPeers", stop);
    if (!peers) {
        return std::unexpected(peers.error());
    }
    const auto node = ask({"GetNode", {{"WithVolatile", "true"}}, {}}, "NodeData", stop);
    if (!node) {
        return std::unexpected(node.error());
    }
    // "BACKED OFF" is a connected node that is busy for a moment.
    const auto carries = [](const FcpMessage& peer) {
        const QByteArray status = peer.fields.value("volatile.status");
        return peer.name == "Peer" && peer.fields.value("seed") != "true" && (status == "CONNECTED" || status == "BACKED OFF");
    };
    const auto& fields = node->last().fields;
    return FcpNodeState{int(std::ranges::count_if(*peers, carries)), fields.value("volatile.totalInputBytes").toULongLong(), fields.value("volatile.totalOutputBytes").toULongLong()};
}

} // namespace mse
