/// @file AddressPolicy.h
/// Rules about hosts and addresses (protection against SSRF and leaks).
#pragma once

#include <QString>

struct sockaddr;

namespace mse {

/// True for a globally routable unicast address. Loopback, private, link-local,
/// shared, documentation, multicast and reserved ranges are refused, also when an
/// IPv4 address is embedded in an IPv6 one.
[[nodiscard]] bool isPublicAddress(const sockaddr* address);
/// Same check for a literal, such as "192.168.1.1" or "::1".
[[nodiscard]] bool isPublicAddress(const QString& literal);

/// True for a name that ends with ".onion".
[[nodiscard]] bool isOnionHost(const QString& host);
/// Verifies the length, the version and the checksum of a version 3 onion address.
/// A mistyped address is refused before any connection.
[[nodiscard]] bool isValidOnionHost(const QString& host);

/// True for a name of the I2P network, which ends with ".i2p".
[[nodiscard]] bool isI2pHost(const QString& host);
/// True for the key of a freesite, such as "USK@.../name/1/".
[[nodiscard]] bool isHyphanetKey(const QString& text);
/// Site that a regular browser cannot open, and that must never reach the DNS.
[[nodiscard]] inline bool isHiddenHost(const QString& host) { return isOnionHost(host) || isI2pHost(host); }

} // namespace mse
