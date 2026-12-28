#include "core/DomainInspector.h"

#include "core/AddressPolicy.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <arpa/inet.h>
#include <netdb.h>

namespace mse {
namespace {

QStringList resolve(const QString& host)
{
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* list = nullptr;
    QStringList addresses;
    if (getaddrinfo(host.toLatin1().constData(), nullptr, &hints, &list) == 0) {
        for (const addrinfo* entry = list; entry; entry = entry->ai_next) {
            char text[NI_MAXHOST] = "";
            if (getnameinfo(entry->ai_addr, entry->ai_addrlen, text, sizeof text, nullptr, 0, NI_NUMERICHOST) == 0) {
                addresses.append(QString::fromLatin1(text));
            }
        }
        freeaddrinfo(list);
    }
    addresses.removeDuplicates();
    return addresses;
}

bool belongsTo(const QString& host, const QString& domain)
{
    return host == domain || host.endsWith(u'.' + domain);
}

} // namespace

QString DomainInspector::rdapServer(const QByteArray& bootstrap, const QString& topLevelDomain)
{
    const auto services = QJsonDocument::fromJson(bootstrap).object()[QStringLiteral("services")].toArray();
    for (const auto& service : services) {
        for (const auto& name : service[0].toArray()) {
            if (name.toString().compare(topLevelDomain, Qt::CaseInsensitive) != 0) {
                continue;
            }
            for (const auto& url : service[1].toArray()) {
                if (url.toString().startsWith(QLatin1String("https://"))) {
                    return url.toString();
                }
            }
        }
    }
    return {};
}

void DomainInspector::readRdap(const QByteArray& json, DomainReport& report)
{
    const auto root = QJsonDocument::fromJson(json).object();
    report.domain = root[QStringLiteral("ldhName")].toString(report.domain).toLower();
    for (const auto& status : root[QStringLiteral("status")].toArray()) {
        report.statuses.append(status.toString());
    }
    for (const auto& server : root[QStringLiteral("nameservers")].toArray()) {
        QString name = server[QStringLiteral("ldhName")].toString().toLower();
        report.nameServers.append(name.endsWith(u'.') ? name.chopped(1) : name);
    }
    for (const auto& event : root[QStringLiteral("events")].toArray()) {
        const auto date = QDateTime::fromString(event[QStringLiteral("eventDate")].toString(), Qt::ISODate);
        const QString action = event[QStringLiteral("eventAction")].toString();
        if (action == QLatin1String("registration")) {
            report.registered = date;
        } else if (action == QLatin1String("expiration")) {
            report.expires = date;
        }
    }
    for (const auto& entity : root[QStringLiteral("entities")].toArray()) {
        if (!entity[QStringLiteral("roles")].toArray().contains(QStringLiteral("registrar"))) {
            continue;
        }
        for (const auto& property : entity[QStringLiteral("vcardArray")][1].toArray()) { // jCard, RFC 7095.
            if (property[0].toString() == QLatin1String("fn")) {
                report.registrar = property[3].toString();
            }
        }
    }
}

void DomainInspector::queryRegistry(const QString& host, DomainReport& report, const std::stop_token& stop)
{
    HttpRequest request;
    request.url = QUrl(QStringLiteral("https://data.iana.org/rdap/dns.json"));
    request.cacheFor = std::chrono::hours{24};
    const auto bootstrap = m_http.fetch(request, stop);
    if (!bootstrap) {
        report.registryError = bootstrap.error().message;
        return;
    }
    const QStringList labels = host.split(u'.');
    const QString server = rdapServer(bootstrap->body, labels.last());
    if (server.isEmpty()) {
        report.registryError = QStringLiteral("The registry of .%1 has no RDAP service").arg(labels.last());
        return;
    }
    // Registries sell names on two or three levels ("example.org", "example.co.uk"). The longest
    // comes first, because "co.uk" exists in the registry too.
    for (qsizetype count = std::min<qsizetype>(3, labels.size()); count >= 2; --count) {
        const QString domain = labels.mid(labels.size() - count).join(u'.');
        HttpRequest query;
        query.url = QUrl(server + (server.endsWith(u'/') ? QString() : QStringLiteral("/")) +
                         QStringLiteral("domain/") + domain);
        query.headers["Accept"] = "application/rdap+json";
        const auto answer = m_http.fetch(query, stop);
        if (answer) {
            report.domain = domain;
            report.registryError.clear();
            readRdap(answer->body, report);
            return;
        }
        report.registryError = answer.error().message;
    }
}

Result<DomainReport> DomainInspector::inspect(const QUrl& site, std::stop_token stop)
{
    const QString host = site.host().toLower();
    if (host.isEmpty() || !host.contains(u'.')) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("This address has no domain name"));
    }
    DomainReport report;
    report.domain = host.section(u'.', -2);
    if (isOnionHost(host)) {
        report.domain = host;
        report.registryError = QStringLiteral("Onion addresses have no registry");
    } else {
        report.addresses = m_useDns ? resolve(host) : QStringList();
        queryRegistry(host, report, stop);
    }
    HttpRequest page;
    page.url = site;
    page.url.setPath(QStringLiteral("/"));
    page.url.setQuery(QString());
    page.viaTor = isOnionHost(host);
    page.timeout = std::chrono::seconds(page.viaTor ? 45 : 15);
    const auto answer = m_http.send(page, stop);
    if (!answer) {
        report.siteError = answer.error().message;
        return report;
    }
    report.httpStatus = answer->status;
    if (!belongsTo(answer->url.host().toLower(), report.domain)) {
        report.movedTo = answer->url;
    }
    return report;
}

} // namespace mse
