#include "core/Capsule.h"

#include "core/AddressPolicy.h"
#include "core/Files.h"
#include "core/TrafficMeter.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>

#include <curl/curl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace mse {
namespace {

constexpr int kGeminiPort = 1965;
constexpr int kGopherPort = 70;
constexpr int kMaxHops = 5;
constexpr qsizetype kMaxPage = 4 << 20;
constexpr char kGemini[] = "text/gemini";
constexpr char kMenu[] = "text/gopher-menu";

bool isGemini(const QUrl& url)
{
    return url.scheme() == QLatin1String("gemini");
}

/// Only the public addresses, when the connection is direct.
curl_socket_t openPublicSocket(void* direct, curlsocktype, curl_sockaddr* address)
{
    if (*static_cast<bool*>(direct) && !isPublicAddress(&address->addr)) {
        return CURL_SOCKET_BAD;
    }
    return ::socket(address->family, address->socktype | SOCK_CLOEXEC, address->protocol);
}

void readCertificate(CURL* curl, CapsuleReply& reply)
{
    curl_certinfo* chain = nullptr;
    if (curl_easy_getinfo(curl, CURLINFO_CERTINFO, &chain) != CURLE_OK || !chain || chain->num_of_certs < 1) {
        return;
    }
    for (const auto* line = chain->certinfo[0]; line; line = line->next) {
        const QByteArray text(line->data);
        if (text.startsWith("Cert:")) {
            reply.certificate = QCryptographicHash::hash(text.mid(5).trimmed(), QCryptographicHash::Sha256).toHex();
        }
    }
    reply.certificateEnd = certificateEnd(chain->certinfo[0]);
}

Result<CapsuleReply> exchange(const NetworkOptions& options, const TorPortProvider& tor, TrafficMeter* meter, const CapsuleExchange& order, const std::stop_token& stop)
{
    const bool gemini = isGemini(order.url);
    const QString host = order.url.host();
    if (options.httpsOnly && !gemini) {
        return fail(ErrorCode::Blocked, QStringLiteral("%1 has no encrypted connection").arg(host));
    }
    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    CURL* curl = handle.get();
    const QByteArray address = (gemini ? QByteArray("https://") : QByteArray("http://")) + QUrl::toAce(host) + ':' +
                               QByteArray::number(order.url.port(gemini ? kGeminiPort : kGopherPort)) + '/';
    QByteArray proxy = options.proxy.toUtf8();
    if (options.torForEverything || isOnionHost(host)) {
        const auto port = tor ? tor(stop) : fail(ErrorCode::Unavailable, QStringLiteral("Tor is not available"));
        if (!port) {
            return std::unexpected(port.error());
        }
        proxy = "socks5h://127.0.0.1:" + QByteArray::number(*port);
    }
    bool direct = proxy.isEmpty();
    char message[CURL_ERROR_SIZE] = "";
    curl_easy_setopt(curl, CURLOPT_URL, address.constData());
    curl_easy_setopt(curl, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(curl, CURLOPT_PROXY, proxy.constData());
    curl_easy_setopt(curl, CURLOPT_NOPROXY, "");
    curl_easy_setopt(curl, CURLOPT_HTTPPROXYTUNNEL, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, long(order.timeout.count()));
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, message);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, long(CURL_SSLVERSION_TLSv1_2));
    curl_easy_setopt(curl, CURLOPT_SSL_ENABLE_ALPN, 0L);
    // These certificates are self-signed: CapsuleClient compares them with the known one.
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_CERTINFO, 1L);
    curl_easy_setopt(curl, CURLOPT_OPENSOCKETFUNCTION, openPublicSocket);
    curl_easy_setopt(curl, CURLOPT_OPENSOCKETDATA, &direct);
    QElapsedTimer timer;
    timer.start();
    const auto failure = [&](ErrorCode code, const QString& reason) { return fail(code, QStringLiteral("%1: %2").arg(host, reason)); };
    if (const CURLcode code = curl_easy_perform(curl); code != CURLE_OK) {
        return failure(code == CURLE_OPERATION_TIMEDOUT ? ErrorCode::Timeout : ErrorCode::Network, QString::fromUtf8(*message ? message : curl_easy_strerror(code)));
    }
    CapsuleReply reply;
    if (gemini) {
        readCertificate(curl, reply);
    }
    curl_socket_t socket = CURL_SOCKET_BAD;
    curl_easy_getinfo(curl, CURLINFO_ACTIVESOCKET, &socket);
    const Channel channel = !direct && isOnionHost(host) ? Channel::Tor : gemini ? Channel::Gemini : Channel::Gopher;
    TrafficMeter::Reading reading;
    if (meter) {
        meter->connected(channel);
    }
    qsizetype sent = 0;
    char buffer[16384];
    Status outcome;
    while (outcome) {
        if (stop.stop_requested()) {
            outcome = fail(ErrorCode::Cancelled, QStringLiteral("Cancelled"));
        } else if (timer.elapsed() > order.timeout.count()) {
            outcome = failure(ErrorCode::Timeout, QStringLiteral("no answer in time"));
        } else if (reply.data.size() > kMaxPage) {
            outcome = failure(ErrorCode::Format, QStringLiteral("the answer is too large"));
        } else {
            size_t count = 0;
            const bool sending = sent < order.request.size();
            const CURLcode code = sending ? curl_easy_send(curl, order.request.constData() + sent, size_t(order.request.size() - sent), &count)
                                          : curl_easy_recv(curl, buffer, sizeof buffer, &count);
            if (code == CURLE_AGAIN) {
                pollfd waiting{socket, short(sending ? POLLOUT : POLLIN), 0};
                ::poll(&waiting, 1, 100);
            } else if (code != CURLE_OK || (count == 0 && !sending)) {
                break; // The end of the connection is the end of the answer.
            } else if (sending) {
                sent += qsizetype(count);
            } else {
                reply.data.append(buffer, qsizetype(count));
            }
        }
    }
    if (meter) {
        meter->update(channel, int(socket), reading);
        meter->add({QDateTime::currentDateTime(), channel, host, outcome ? QStringLiteral("OK") : outcome.error().message, reading.received, reading.sent, timer.elapsed(), !outcome});
    }
    if (!outcome) {
        return std::unexpected(outcome.error());
    }
    return reply;
}

/// Address of an item of a Gopher menu.
QUrl menuAddress(QChar type, const QStringList& fields)
{
    const QString selector = fields.value(1);
    if (type == u'h' && selector.startsWith(QLatin1String("URL:"))) {
        return QUrl(selector.mid(4));
    }
    QUrl url;
    url.setScheme(QStringLiteral("gopher"));
    url.setHost(fields.value(2));
    if (const int port = fields.value(3).trimmed().toInt(); port != kGopherPort && port > 0) {
        url.setPort(port);
    }
    url.setPath(u'/' + QString(type) + selector);
    return url;
}

} // namespace

bool isCapsule(const QUrl& url)
{
    return isGemini(url) || url.scheme() == QLatin1String("gopher");
}

CapsuleTransport createCapsuleTransport(NetworkOptionsProvider options, TorPortProvider tor, TrafficMeter* meter)
{
    return [options = std::move(options), tor = std::move(tor), meter](const CapsuleExchange& order, const std::stop_token& stop) {
        return exchange(options(), tor, meter, order, stop);
    };
}

CapsuleClient::CapsuleClient(CapsuleTransport transport, QString pinFile) : m_transport(std::move(transport)), m_file(std::move(pinFile))
{
}

Status CapsuleClient::verify(const QString& host, const CapsuleReply& reply)
{
    if (reply.certificate.isEmpty()) {
        return fail(ErrorCode::Certificate, QStringLiteral("%1 has no certificate").arg(host));
    }
    const QMutexLocker lock(&m_mutex);
    auto known = QJsonDocument::fromJson(readFile(m_file).value_or(QByteArray())).object();
    const auto before = known.value(host).toObject();
    const QString hash = QString::fromLatin1(reply.certificate);
    if (before.value(QStringLiteral("sha256")).toString() == hash) {
        return {};
    }
    const auto end = QDateTime::fromString(before.value(QStringLiteral("end")).toString(), Qt::ISODate);
    if (!before.isEmpty() && end > QDateTime::currentDateTimeUtc()) {
        return fail(ErrorCode::Certificate, QStringLiteral("%1 shows another certificate than before. Somebody may be reading the connection").arg(host));
    }
    known[host] = QJsonObject{{QStringLiteral("sha256"), hash}, {QStringLiteral("end"), reply.certificateEnd.toString(Qt::ISODate)}};
    return writeFile(m_file, QJsonDocument(known).toJson(QJsonDocument::Compact));
}

Result<HttpResponse> CapsuleClient::fetch(const QUrl& url, const std::stop_token& stop, std::chrono::milliseconds timeout)
{
    QUrl current = url;
    for (int hop = 0; hop <= kMaxHops; ++hop) {
        if (!current.isValid() || current.host().isEmpty() || !isCapsule(current)) {
            return fail(ErrorCode::InvalidArgument, QStringLiteral("This page leaves the network: %1").arg(current.toString()));
        }
        HttpResponse page;
        page.status = 200;
        page.url = current;
        if (!isGemini(current)) {
            const QString path = current.path(QUrl::FullyDecoded);
            const QChar type = path.size() > 1 ? path[1] : u'1';
            QByteArray selector = path.mid(2).toUtf8();
            if (current.hasQuery()) {
                selector += '\t' + current.query(QUrl::FullyDecoded).toUtf8();
            }
            selector.replace('\r', ' ').replace('\n', ' ');
            auto reply = m_transport({current, selector + "\r\n", timeout}, stop);
            if (!reply) {
                return std::unexpected(reply.error());
            }
            page.headers["content-type"] = type == u'1' || type == u'7' ? kMenu : type == u'0' ? "text/plain" : "application/octet-stream";
            page.body = std::move(reply->data);
            return page;
        }
        if (current.path().isEmpty()) {
            current.setPath(QStringLiteral("/"));
        }
        auto reply = m_transport({current, current.toEncoded(QUrl::RemoveFragment | QUrl::RemoveUserInfo) + "\r\n", timeout}, stop);
        if (!reply) {
            return std::unexpected(reply.error());
        }
        if (const auto trusted = verify(current.authority(), *reply); !trusted) {
            return std::unexpected(trusted.error());
        }
        const auto end = reply->data.indexOf('\n');
        const QByteArray header = reply->data.left(std::max<qsizetype>(0, end)).trimmed();
        const int status = header.left(2).toInt();
        const QByteArray meta = header.mid(3).trimmed();
        if (status >= 30 && status < 40) {
            current = current.resolved(QUrl(QString::fromUtf8(meta)));
            continue;
        }
        if (status < 20 || status >= 30) {
            return fail(ErrorCode::Network, QStringLiteral("%1 answered %2 %3").arg(current.host()).arg(status).arg(QString::fromUtf8(meta)));
        }
        page.url = current;
        page.headers["content-type"] = meta.isEmpty() ? kGemini : meta;
        page.body = reply->data.mid(end + 1);
        return page;
    }
    return fail(ErrorCode::Network, QStringLiteral("%1 redirects too many times").arg(url.host()));
}

QList<CapsuleLink> capsuleLinks(const HttpResponse& page)
{
    const QByteArray type = page.headers.value("content-type");
    QList<CapsuleLink> links;
    const auto lines = QString::fromUtf8(page.body).split(u'\n');
    if (type.startsWith(kMenu)) {
        for (const auto& line : lines) {
            const auto fields = line.split(u'\t');
            if (fields.size() < 4 || fields[0].isEmpty() || fields[0][0] == u'i' || fields[0][0] == u'3') {
                continue;
            }
            const QUrl url = menuAddress(fields[0][0], fields);
            if (url.isValid() && !url.host().isEmpty()) {
                links.append({url, fields[0].mid(1).simplified(), {}});
            }
        }
    } else if (type.startsWith(kGemini)) {
        static const QRegularExpression link(QStringLiteral("^=>\\s*(\\S+)\\s*(.*)$"));
        for (const auto& line : lines) {
            if (const auto match = link.match(line.trimmed()); match.hasMatch()) {
                const QString text = match.captured(2).simplified();
                links.append({page.url.resolved(QUrl(match.captured(1))), text.isEmpty() ? match.captured(1) : text, {}});
            } else if (line.startsWith(u'>') && !links.isEmpty() && links.last().summary.size() < 600) {
                links.last().summary = (links.last().summary + u' ' + line.mid(1)).simplified();
            }
        }
    }
    return links;
}

QString capsuleHtml(const HttpResponse& page)
{
    const QByteArray type = page.headers.value("content-type");
    const auto anchor = [](const QUrl& url, const QString& text) {
        return QStringLiteral("<p><a href=\"") + url.toString(QUrl::FullyEncoded).toHtmlEscaped() + QStringLiteral("\">") + text.toHtmlEscaped() + QStringLiteral("</a></p>");
    };
    QString html;
    bool verbatim = false;
    for (const auto& raw : QString::fromUtf8(page.body).split(u'\n')) {
        const QString line = raw.endsWith(u'\r') ? raw.chopped(1) : raw;
        if (type.startsWith(kMenu)) {
            const auto fields = line.split(u'\t');
            if (line == QLatin1String(".") || fields[0].isEmpty()) {
                continue;
            }
            const QString text = fields[0].mid(1);
            html += fields[0][0] == u'i' || fields[0][0] == u'3' || fields.size() < 4 ? QStringLiteral("<pre>") + text.toHtmlEscaped() + QStringLiteral("</pre>")
                                                                                      : anchor(menuAddress(fields[0][0], fields), text);
        } else if (line.startsWith(QLatin1String("```"))) {
            verbatim = !verbatim;
            html += verbatim ? QStringLiteral("<pre>") : QStringLiteral("</pre>");
        } else if (verbatim) {
            html += line.toHtmlEscaped() + u'\n';
        } else if (line.startsWith(QLatin1String("=>"))) {
            const QString target = line.mid(2).trimmed();
            const QString address = target.section(QRegularExpression(QStringLiteral("\\s")), 0, 0);
            const QString text = target.mid(address.size()).trimmed();
            html += anchor(page.url.resolved(QUrl(address)), text.isEmpty() ? address : text);
        } else if (line.startsWith(u'#')) {
            const int level = int(std::min<qsizetype>(3, line.indexOf(QRegularExpression(QStringLiteral("[^#]")))));
            html += QStringLiteral("<h%1>").arg(std::max(1, level)) + line.mid(std::max(1, level)).trimmed().toHtmlEscaped() + QStringLiteral("</h%1>").arg(std::max(1, level));
        } else if (line.startsWith(QLatin1String("* "))) {
            html += QStringLiteral("<ul><li>") + line.mid(2).toHtmlEscaped() + QStringLiteral("</li></ul>");
        } else if (line.startsWith(u'>')) {
            html += QStringLiteral("<blockquote>") + line.mid(1).toHtmlEscaped() + QStringLiteral("</blockquote>");
        } else {
            html += QStringLiteral("<p>") + line.toHtmlEscaped() + QStringLiteral("</p>");
        }
    }
    return html + (verbatim ? QStringLiteral("</pre>") : QString());
}

Result<QList<SearchResult>> CapsuleProvider::search(const SearchContext& context)
{
    const QUrl address = buildUrl(context.source, context.query, context.credentials);
    const auto page = m_client.fetch(address, context.stop, std::chrono::seconds(context.source.timeout));
    if (!page) {
        return std::unexpected(page.error());
    }
    static const QRegularExpression number(QStringLiteral("^\\d+\\.\\s+"));
    const bool own = context.source.options[QStringLiteral("ownLinks")].toBool();
    QList<SearchResult> results;
    for (const auto& link : capsuleLinks(*page)) {
        if (results.size() >= context.query.limit || (!own && link.url.host() == page->url.host())) {
            continue;
        }
        SearchResult result;
        result.title = QString(link.text).remove(number);
        result.url = link.url;
        result.summary = link.summary;
        if (completeResult(context, page->url, result)) {
            result.position = int(results.size());
            results.append(std::move(result));
        }
    }
    return results;
}

} // namespace mse
