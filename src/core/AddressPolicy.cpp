#include "core/AddressPolicy.h"

#include <QRegularExpression>
#include <QCryptographicHash>

#include <array>
#include <cstring>

#include <arpa/inet.h>
#include <netinet/in.h>

namespace mse {
namespace {

struct Range4
{
    quint32 network;
    int bits;
};

// Special-purpose registry of the IANA (RFC 6890), and multicast.
constexpr std::array kReserved4{
    Range4{0x00000000, 8},  Range4{0x0A000000, 8},  Range4{0x64400000, 10}, Range4{0x7F000000, 8},
    Range4{0xA9FE0000, 16}, Range4{0xAC100000, 12}, Range4{0xC0000000, 24}, Range4{0xC0000200, 24},
    Range4{0xC0586300, 24}, Range4{0xC0A80000, 16}, Range4{0xC6120000, 15}, Range4{0xC6336400, 24},
    Range4{0xCB007100, 24}, Range4{0xE0000000, 3},
};

bool isPublic4(quint32 address)
{
    for (const auto& range : kReserved4) {
        const quint32 mask = ~quint32{0} << (32 - range.bits);
        if ((address & mask) == range.network) {
            return false;
        }
    }
    return true;
}

quint32 word(const unsigned char* bytes)
{
    quint32 value = 0;
    std::memcpy(&value, bytes, sizeof value);
    return ntohl(value);
}

bool isPublic6(const in6_addr& address)
{
    const unsigned char* bytes = address.s6_addr;
    if (IN6_IS_ADDR_V4MAPPED(&address)) {
        return isPublic4(word(bytes + 12));
    }
    if (word(bytes) == 0x0064FF9B) { // NAT64: the IPv4 address comes last.
        return word(bytes + 4) == 0 && word(bytes + 8) == 0 && isPublic4(word(bytes + 12));
    }
    if (bytes[0] == 0x20 && bytes[1] == 0x02) { // 6to4: the IPv4 address follows.
        return isPublic4(word(bytes + 2));
    }
    if (word(bytes) == 0x20010DB8 || word(bytes) == 0x20010000) { // Documentation, Teredo.
        return false;
    }
    return (bytes[0] & 0xE0) == 0x20; // 2000::/3 is the only global unicast range.
}

} // namespace

bool isPublicAddress(const sockaddr* address)
{
    if (address->sa_family == AF_INET) {
        sockaddr_in in{};
        std::memcpy(&in, address, sizeof in);
        return isPublic4(ntohl(in.sin_addr.s_addr));
    }
    if (address->sa_family == AF_INET6) {
        sockaddr_in6 in{};
        std::memcpy(&in, address, sizeof in);
        return isPublic6(in.sin6_addr);
    }
    return false;
}

bool isPublicAddress(const QString& literal)
{
    const QByteArray text = literal.toLatin1();
    in_addr four{};
    in6_addr six{};
    if (inet_pton(AF_INET, text.constData(), &four) == 1) {
        return isPublic4(ntohl(four.s_addr));
    }
    return inet_pton(AF_INET6, text.constData(), &six) == 1 && isPublic6(six);
}

bool isOnionHost(const QString& host)
{
    return host.endsWith(QLatin1String(".onion"), Qt::CaseInsensitive);
}

bool isI2pHost(const QString& host)
{
    return host.endsWith(QLatin1String(".i2p"), Qt::CaseInsensitive);
}

bool isHyphanetKey(const QString& text)
{
    static const QRegularExpression pattern(QStringLiteral("^(USK|SSK)@[\\w~,-]+/[^\\s?#\"<>{}]+$"));
    return pattern.match(text).hasMatch();
}

bool isValidOnionHost(const QString& host)
{
    if (!isOnionHost(host)) {
        return false;
    }
    const QString label = host.toLower().chopped(6).section(u'.', -1);
    if (label.size() != 56) {
        return false;
    }
    QByteArray decoded;
    quint32 buffer = 0;
    int bits = 0;
    for (const QChar character : label) {
        const char16_t code = character.unicode();
        quint32 value = 0;
        if (code >= u'a' && code <= u'z') {
            value = quint32(code - u'a');
        } else if (code >= u'2' && code <= u'7') {
            value = quint32(code - u'2' + 26);
        } else {
            return false;
        }
        buffer = (buffer << 5) | value;
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            decoded.append(char((buffer >> bits) & 0xFF));
        }
    }
    // Public key (32 bytes), checksum (2 bytes), version (1 byte): rend-spec-v3.
    const QByteArray key = decoded.left(32);
    const QByteArray digest =
        QCryptographicHash::hash(".onion checksum" + key + '\x03', QCryptographicHash::Sha3_256);
    return decoded.at(34) == '\x03' && decoded.mid(32, 2) == digest.left(2);
}

} // namespace mse
