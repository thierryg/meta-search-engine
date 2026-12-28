/// @file ServerMet.h
/// Lists of eD2k servers: file format and synchronization.
#pragma once

#include "core/Http.h"
#include "core/Result.h"
#include "core/Settings.h"

#include <QList>

namespace mse {

struct Ed2kServer
{
    quint32 address{0}; ///< Host byte order.
    quint16 port{0};
    QString name;
    QString description;

    [[nodiscard]] QString addressText() const;
    [[nodiscard]] bool isAcceptable() const; ///< Public address and valid port.
};

/// Reads the binary format `server.met` of eMule and aMule.
class ServerMet
{
public:
    [[nodiscard]] static Result<QList<Ed2kServer>> parse(const QByteArray& data);
    /// Accepts server.met, the same compressed with gzip, or a page with ed2k://|server| links.
    [[nodiscard]] static Result<QList<Ed2kServer>> parseAny(const QByteArray& data);
};

/// Downloads the enabled lists and merges them.
class ServerListSync
{
public:
    struct Outcome
    {
        QString name;
        int servers{0};
        QString error; ///< Empty after a success.
    };
    struct Report
    {
        QList<Ed2kServer> servers;
        QList<Outcome> outcomes;
    };

    explicit ServerListSync(HttpClient& http) : m_http(http) {}

    /// A failed list never prevents the others from being used. Private addresses are ignored.
    [[nodiscard]] Report download(const QList<ServerListSource>& lists, std::stop_token stop = {});

private:
    HttpClient& m_http;
};

} // namespace mse
