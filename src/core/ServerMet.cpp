#include "core/ServerMet.h"

#include "core/AddressPolicy.h"
#include "core/Files.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QtEndian>

#include <arpa/inet.h>
#include <unistd.h>

namespace mse {
namespace {

constexpr quint8 kHeaderEmule = 0xE0;
constexpr quint8 kHeaderEdonkey = 0x0E;
constexpr quint32 kMaxServers = 10000;
constexpr quint32 kMaxTags = 64;
constexpr quint8 kTagName = 0x01;
constexpr quint8 kTagDescription = 0x0B;

/// Little-endian reader that never leaves the buffer.
class Reader
{
public:
    explicit Reader(const QByteArray& data) : m_data(data) {}

    [[nodiscard]] bool failed() const { return m_failed; }
    template <typename T> T number()
    {
        const QByteArray raw = bytes(qsizetype(sizeof(T)));
        return raw.isEmpty() ? T{} : qFromLittleEndian<T>(raw.constData());
    }
    QByteArray bytes(qsizetype count)
    {
        if (m_failed || count < 0 || count > m_data.size() - m_position) {
            m_failed = true;
            return {};
        }
        m_position += count;
        return m_data.mid(m_position - count, count);
    }

private:
    const QByteArray& m_data;
    qsizetype m_position{0};
    bool m_failed{false};
};

void readTag(Reader& reader, Ed2kServer& server)
{
    const auto rawType = reader.number<quint8>();
    // With the high bit, the name is one byte long and has no length.
    const QByteArray name = reader.bytes(rawType & 0x80 ? 1 : reader.number<quint16>());
    const quint8 type = rawType & 0x7F;
    QByteArray text;
    switch (type) {
    case 0x01: reader.bytes(16); break;
    case 0x02: text = reader.bytes(reader.number<quint16>()); break;
    case 0x03: case 0x04: reader.bytes(4); break;
    case 0x05: case 0x09: reader.bytes(1); break;
    case 0x07: reader.bytes(reader.number<quint32>()); break;
    case 0x08: reader.bytes(2); break;
    case 0x0B: reader.bytes(8); break;
    default:
        if (type >= 0x11 && type <= 0x20) { // Short strings: the type contains the length.
            text = reader.bytes(type - 0x10);
        } else {
            reader.bytes(-1); // The size of an unknown type is unknown too.
        }
    }
    if (name == QByteArray(1, char(kTagName))) {
        server.name = QString::fromUtf8(text);
    } else if (name == QByteArray(1, char(kTagDescription))) {
        server.description = QString::fromUtf8(text);
    }
}

} // namespace

QString Ed2kServer::addressText() const
{
    return QStringLiteral("%1.%2.%3.%4").arg(address >> 24).arg((address >> 16) & 255).arg((address >> 8) & 255).arg(address & 255);
}

bool Ed2kServer::isAcceptable() const
{
    return port != 0 && isPublicAddress(addressText());
}

Result<QList<Ed2kServer>> ServerMet::parse(const QByteArray& data)
{
    Reader reader(data);
    const auto header = reader.number<quint8>();
    const auto count = reader.number<quint32>();
    if (reader.failed() || (header != kHeaderEmule && header != kHeaderEdonkey) || count > kMaxServers) {
        return fail(ErrorCode::Format, QStringLiteral("This is not a server.met file"));
    }
    QList<Ed2kServer> servers;
    for (quint32 i = 0; i < count; ++i) {
        Ed2kServer server;
        server.address = qToBigEndian(qToLittleEndian(reader.number<quint32>())); // Stored in network order.
        server.port = reader.number<quint16>();
        const auto tags = reader.number<quint32>();
        if (tags > kMaxTags) {
            return fail(ErrorCode::Format, QStringLiteral("The server.met file is damaged"));
        }
        for (quint32 tag = 0; tag < tags; ++tag) {
            readTag(reader, server);
        }
        if (reader.failed()) {
            return fail(ErrorCode::Format, QStringLiteral("The server.met file is incomplete"));
        }
        servers.append(std::move(server));
    }
    return servers;
}

Result<QList<Ed2kServer>> ServerMet::parseAny(const QByteArray& data)
{
    if (data.startsWith("\x1f\x8b")) {
        const auto content = gunzip(data, 4 * 1024 * 1024);
        return content ? parse(*content) : std::unexpected(content.error());
    }
    if (auto servers = parse(data)) {
        return servers;
    }
    static const QRegularExpression link(
        QStringLiteral("ed2k://\\|server\\|(\\d{1,3}(?:\\.\\d{1,3}){3})\\|(\\d{1,5})\\|"));
    QList<Ed2kServer> servers;
    for (auto it = link.globalMatch(QString::fromLatin1(data)); it.hasNext() && servers.size() < kMaxServers;) {
        const auto match = it.next();
        in_addr address{};
        const uint port = match.captured(2).toUInt();
        if (inet_pton(AF_INET, match.captured(1).toLatin1().constData(), &address) == 1 && port < 65536) {
            servers.append({ntohl(address.s_addr), quint16(port), {}, {}});
        }
    }
    if (servers.isEmpty()) {
        return fail(ErrorCode::Format, QStringLiteral("The answer contains no list of servers"));
    }
    return servers;
}

ServerListSync::Report ServerListSync::download(const QList<ServerListSource>& lists, std::stop_token stop)
{
    Report report;
    QSet<QPair<quint32, quint16>> known;
    for (const auto& list : lists) {
        if (!list.enabled) {
            continue;
        }
        HttpRequest request;
        request.url = QUrl(list.url);
        request.maxBytes = 4 * 1024 * 1024;
        const auto response = m_http.fetch(request, stop);
        const auto servers = response ? ServerMet::parseAny(response->body)
                                      : Result<QList<Ed2kServer>>(std::unexpected(response.error()));
        Outcome outcome{list.name, 0, servers ? QString() : servers.error().message};
        for (const auto& server : servers.value_or(QList<Ed2kServer>())) {
            if (!server.isAcceptable()) {
                continue;
            }
            ++outcome.servers;
            if (!known.contains({server.address, server.port})) {
                known.insert({server.address, server.port});
                report.servers.append(server);
            }
        }
        report.outcomes.append(std::move(outcome));
    }
    return report;
}

} // namespace mse
