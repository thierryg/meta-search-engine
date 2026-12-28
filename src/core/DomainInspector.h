/// @file DomainInspector.h
/// Verification of a domain with the DNS and with its registry.
#pragma once

#include "core/Http.h"

#include <QDateTime>
#include <QStringList>

namespace mse {

struct DomainReport
{
    QString domain;         ///< Registered domain, such as "example.org".
    QStringList addresses;  ///< Answers of the DNS.
    QString registrar;
    QStringList statuses;   ///< For example "active" or "client hold".
    QStringList nameServers;
    QDateTime registered;
    QDateTime expires;
    QString registryError;  ///< Reason why the registry data is missing.
    int httpStatus{0};      ///< 0 when the site does not answer.
    QString siteError;
    QUrl movedTo;           ///< Set when the site redirects to another domain.
};

/// Uses RDAP (RFC 9082), the successor of WHOIS, with the official list of registries
/// published by the IANA. The redirection of the site itself tells its new address.
class DomainInspector
{
public:
    /// Without `useDns`, no name is given to the resolver of the system.
    explicit DomainInspector(HttpClient& http, bool useDns = true) : m_http(http), m_useDns(useDns) {}

    [[nodiscard]] Result<DomainReport> inspect(const QUrl& site, std::stop_token stop = {});

    /// Address of the RDAP server of a top-level domain, from the bootstrap file (RFC 9224).
    [[nodiscard]] static QString rdapServer(const QByteArray& bootstrap, const QString& topLevelDomain);
    /// Copies the registry data into the report.
    static void readRdap(const QByteArray& json, DomainReport& report);

private:
    void queryRegistry(const QString& host, DomainReport& report, const std::stop_token& stop);

    HttpClient& m_http;
    bool m_useDns;
};

} // namespace mse
