#include "core/Http.h"

#include "core/AddressPolicy.h"
#include "core/TrafficMeter.h"

#include <thread>

#include <curl/curl.h>

#include <algorithm>
#include <mutex>
#include <optional>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QElapsedTimer>
#include <QLocale>

namespace mse {
namespace {

constexpr std::chrono::milliseconds kI2pPause{1000};
constexpr int kMaxRedirections = 5;
constexpr int kMaxCacheEntries = 32;
constexpr auto kDnsChoiceLifetime = std::chrono::minutes(10);
/// Services of DNS over HTTPS (RFC 8484) that work with the versions of libcurl of every system.
struct DnsService
{
    const char* id;
    const char* address;
    bool automatic; ///< Candidate for the automatic choice.
};
constexpr DnsService kDnsServices[]{{"dns4eu", "https://unfiltered.joindns4.eu/dns-query", true},
                                    {"cloudflare", "https://1.1.1.1/dns-query", true},
                                    {"fdn", "https://ns0.fdn.fr/dns-query", false}};

/// State shared with the callbacks of libcurl during one transfer.
struct Transfer
{
    const HttpRequest& request;
    const std::stop_token& stop;
    CURL* handle{nullptr};
    bool checkAddress{true};
    qint64 maxBytes{0};
    HttpResponse response{};
    bool tooLarge{false};
    bool refused{false}; ///< The receiver did not want more data.
    bool blocked{false};
    TrafficMeter* meter{nullptr};
    Channel channel{Channel::Https};
    int socket{-1};
    TrafficMeter::Reading reading{};
    quint64 received{0}; ///< Of the previous connections of this request.
    quint64 sent{0};

    void measure()
    {
        if (meter && socket >= 0) {
            meter->update(channel, socket, reading);
        }
    }
};

size_t onBody(char* data, size_t size, size_t count, void* user)
{
    auto& transfer = *static_cast<Transfer*>(user);
    const auto length = static_cast<qsizetype>(size * count);
    if (transfer.request.receiver) {
        long status = 0;
        curl_easy_getinfo(transfer.handle, CURLINFO_RESPONSE_CODE, &status);
        if (status >= 200 && status < 300) {
            transfer.response.status = int(status);
            transfer.refused = !transfer.request.receiver(transfer.response, data, length);
            return transfer.refused ? 0 : size * count;
        }
    }
    if (transfer.response.body.size() + length > transfer.maxBytes) {
        transfer.tooLarge = true;
        return 0;
    }
    transfer.response.body.append(data, length);
    return size * count;
}

size_t onHeader(char* data, size_t size, size_t count, void* user)
{
    auto& headers = static_cast<Transfer*>(user)->response.headers;
    const QByteArray line(data, static_cast<qsizetype>(size * count));
    const auto colon = line.indexOf(':');
    if (colon > 0 && headers.size() < 200) {
        const QByteArray name = line.left(colon).trimmed().toLower();
        const QByteArray value = line.mid(colon + 1).trimmed();
        headers[name] = headers.contains(name) ? headers[name] + '\n' + value : value;
    }
    return size * count;
}

int onProgress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    auto& transfer = *static_cast<Transfer*>(user);
    transfer.measure();
    return transfer.stop.stop_requested() ? 1 : 0;
}

/// Opens the socket only when the address, already resolved, is acceptable. The check
/// and the connection use the same address, so a second DNS answer changes nothing.
curl_socket_t onOpenSocket(void* user, curlsocktype purpose, curl_sockaddr* address)
{
    auto& transfer = *static_cast<Transfer*>(user);
    if (purpose == CURLSOCKTYPE_IPCXN && transfer.checkAddress && !isPublicAddress(&address->addr)) {
        transfer.blocked = true;
        return CURL_SOCKET_BAD;
    }
    const int socket = ::socket(address->family, address->socktype | SOCK_CLOEXEC, address->protocol);
    if (transfer.meter && socket >= 0 && address->socktype == SOCK_STREAM) {
        transfer.measure();
        transfer.socket = socket;
        transfer.reading = {};
        transfer.meter->connected(transfer.channel);
    }
    return socket;
}

int onCloseSocket(void* user, curl_socket_t socket)
{
    auto& transfer = *static_cast<Transfer*>(user);
    if (socket == transfer.socket) {
        transfer.measure();
        transfer.received += transfer.reading.received;
        transfer.sent += transfer.reading.sent;
        transfer.socket = -1;
        transfer.reading = {};
    }
    return ::close(socket);
}

Error describe(CURLcode code, const Transfer& transfer, const char* text)
{
    const QString host = transfer.request.url.host();
    if (transfer.blocked) {
        return {ErrorCode::Blocked, QStringLiteral("%1 leads to a private address").arg(host)};
    }
    if (transfer.tooLarge) {
        return {ErrorCode::Format, QStringLiteral("The answer of %1 is too large").arg(host)};
    }
    if (code == CURLE_ABORTED_BY_CALLBACK || transfer.refused) {
        return {ErrorCode::Cancelled, QStringLiteral("Cancelled")};
    }
    if (code == CURLE_OPERATION_TIMEDOUT) {
        return {ErrorCode::Timeout, QStringLiteral("%1 did not answer in time").arg(host)};
    }
    if (code == CURLE_PEER_FAILED_VERIFICATION || code == CURLE_SSL_CERTPROBLEM) {
        return {ErrorCode::Certificate, QStringLiteral("%1: %2").arg(host, QString::fromUtf8(text))};
    }
    if (transfer.request.viaTor && (code == CURLE_COULDNT_CONNECT || code == CURLE_COULDNT_RESOLVE_PROXY)) {
        return {ErrorCode::Unavailable, QStringLiteral("The Tor proxy does not answer")};
    }
    return {ErrorCode::Network, QStringLiteral("%1: %2").arg(host, QString::fromUtf8(text))};
}

/// The name can be sent to a public DNS.
bool isPublicName(const QString& host)
{
    in6_addr ignored{};
    const QByteArray text = host.toLatin1();
    const bool number = inet_pton(AF_INET, text.constData(), &ignored) == 1 || inet_pton(AF_INET6, text.constData(), &ignored) == 1;
    return !number && host.contains(u'.') && !host.endsWith(QLatin1String(".local")) && !host.endsWith(QLatin1String(".localhost"));
}

/// Sends a real question ("example.com", type A) in the format of RFC 8484.
bool dnsAnswers(const char* address)
{
    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    const QByteArray url = QByteArray(address) + "?dns=AAABAAABAAAAAAAAB2V4YW1wbGUDY29tAAABAAE";
    curl_easy_setopt(handle.get(), CURLOPT_URL, url.constData());
    curl_easy_setopt(handle.get(), CURLOPT_PROXY, "");
    curl_easy_setopt(handle.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle.get(), CURLOPT_TIMEOUT_MS, 1500L);
    curl_easy_setopt(handle.get(), CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(handle.get(), CURLOPT_WRITEFUNCTION, +[](char*, size_t size, size_t count, void*) { return size * count; });
    return curl_easy_perform(handle.get()) == CURLE_OK;
}

Status validate(const HttpRequest& request)
{
    const QString scheme = request.url.scheme();
    if (!request.url.isValid() || request.url.host().isEmpty() ||
        (scheme != QLatin1String("http") && scheme != QLatin1String("https"))) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("Unsupported address"));
    }
    if (isOnionHost(request.url.host())) {
        if (!request.viaTor) {
            return fail(ErrorCode::Blocked, QStringLiteral("Onion addresses need the Tor connection"));
        }
        if (!isValidOnionHost(request.url.host())) {
            return fail(ErrorCode::InvalidArgument, QStringLiteral("Invalid onion address"));
        }
    }
    return {};
}

} // namespace

QDateTime certificateEnd(const curl_slist* certificate)
{
    // A line such as "Expire date:Dec 28 12:00:00 2026 GMT".
    for (const auto* line = certificate; line; line = line->next) {
        const QByteArray text(line->data);
        if (text.startsWith("Expire date:")) {
            const QString date = QString::fromLatin1(text.mid(12)).remove(QStringLiteral("GMT")).simplified();
            QDateTime end = QLocale::c().toDateTime(date, QStringLiteral("MMM d hh:mm:ss yyyy"));
            end = end.isValid() ? end : QDateTime::fromString(date, QStringLiteral("yyyy-MM-dd hh:mm:ss"));
            end.setTimeSpec(Qt::UTC);
            return end;
        }
    }
    return {};
}

Status checkStatus(const Result<HttpResponse>& response, const HttpRequest& request)
{
    if (!response) {
        return std::unexpected(response.error());
    }
    if (response->status < 200 || response->status > 299) {
        const auto code = response->status == 401 || response->status == 403 ? ErrorCode::Auth
                                                                             : ErrorCode::Network;
        return fail(code, QStringLiteral("%1 answered with the HTTP status %2")
                              .arg(request.url.host()).arg(response->status));
    }
    return {};
}

Result<HttpResponse> HttpClient::fetch(const HttpRequest& request, std::stop_token stop)
{
    auto response = send(request, std::move(stop));
    if (const auto accepted = checkStatus(response, request); !accepted) {
        return std::unexpected(accepted.error());
    }
    return response;
}

CurlHttpClient::CurlHttpClient(NetworkOptionsProvider options, TorPortProvider tor, I2pPortProvider i2p, TrafficMeter* meter)
    : m_options(std::move(options)), m_tor(std::move(tor)), m_i2p(std::move(i2p)), m_meter(meter)
{
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

Result<HttpResponse> CurlHttpClient::send(const HttpRequest& request, std::stop_token stop)
{
    HttpRequest current = request;
    current.viaTor = request.viaTor || (m_options().torForEverything && !request.allowPrivate);
    for (int hop = 0; hop <= kMaxRedirections; ++hop) {
        auto response = sendSecurely(current, stop);
        if (!response || !request.redirects || response->status < 301 || response->status > 308 ||
            !response->headers.contains("location")) {
            return response;
        }
        const QUrl next = current.url.resolved(QUrl::fromEncoded(response->headers["location"]));
        if (next.scheme() == QLatin1String("magnet")) { // Not a request: the caller reads the header.
            return response;
        }
        if (current.url.scheme() == QLatin1String("https") && next.scheme() != QLatin1String("https") &&
            !isHiddenHost(next.host())) {
            return fail(ErrorCode::Blocked,
                        QStringLiteral("%1 redirects to an unencrypted page").arg(current.url.host()));
        }
        if (isI2pHost(current.url.host()) && !isI2pHost(next.host())) {
            return fail(ErrorCode::Blocked, QStringLiteral("%1 leaves the I2P network").arg(current.url.host()));
        }
        const bool sameOrigin = next.host() == current.url.host() && next.port() == current.url.port() &&
                                next.scheme() == current.url.scheme();
        if (!sameOrigin) {
            current.user.clear();
            current.password.clear();
            current.headers.remove("Authorization");
            current.headers.remove("Cookie");
        }
        if (response->status <= 303 && current.method != "HEAD") {
            current.method = "GET";
            current.body.clear();
        }
        current.url = next;
    }
    return fail(ErrorCode::Network, QStringLiteral("%1 redirects too many times").arg(request.url.host()));
}

/// The proxy of I2P answers itself while it looks for a site. The site did not receive the request
/// yet, so it can be sent again.
Result<HttpResponse> CurlHttpClient::sendToI2p(const HttpRequest& request, const std::stop_token& stop) const
{
    const auto limit = std::chrono::steady_clock::now() + request.timeout;
    while (true) {
        auto response = sendOnce(request, stop);
        if (!response || response->status != 500 || !response->body.contains("I2Pd HTTP proxy")) {
            return response;
        }
        if (std::chrono::steady_clock::now() + kI2pPause >= limit) {
            return fail(ErrorCode::Network, QStringLiteral("%1 does not answer on I2P").arg(request.url.host()));
        }
        for (const auto end = std::chrono::steady_clock::now() + kI2pPause; std::chrono::steady_clock::now() < end;) {
            if (stop.stop_requested()) {
                return fail(ErrorCode::Cancelled, QStringLiteral("Cancelled"));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
}

Result<HttpResponse> CurlHttpClient::sendSecurely(const HttpRequest& request, const std::stop_token& stop) const
{
    if (isI2pHost(request.url.host())) {
        return sendToI2p(request, stop);
    }
    if (request.url.scheme() != QLatin1String("http") || request.allowPrivate || isHiddenHost(request.url.host())) {
        return sendOnce(request, stop); // Tor and I2P already encrypt the connection to their services.
    }
    if (request.url.port() == -1) {
        HttpRequest secure = request;
        secure.url.setScheme(QStringLiteral("https"));
        secure.timeout = std::min(request.timeout, std::chrono::milliseconds(8000));
        auto response = sendOnce(secure, stop);
        const bool refused = !response && (response.error().code == ErrorCode::Cancelled || response.error().code == ErrorCode::Blocked);
        if (refused || (response && response->status < 400)) {
            return response;
        }
    }
    if (m_options().httpsOnly) {
        return fail(ErrorCode::Blocked, QStringLiteral("%1 has no encrypted connection").arg(request.url.host()));
    }
    return sendOnce(request, stop);
}

QByteArray CurlHttpClient::dnsAddress(const NetworkOptions& options) const
{
    for (const auto& service : kDnsServices) {
        if (options.dns == QLatin1String(service.id)) {
            return service.address;
        }
    }
    if (options.dns != QLatin1String("auto")) {
        return {};
    }
    const QMutexLocker lock(&m_dns->mutex);
    if (const auto now = std::chrono::steady_clock::now(); now >= m_dns->expires) {
        // Some networks block these services. The searches must work there too.
        const auto* found = std::ranges::find_if(kDnsServices, [](const DnsService& service) { return service.automatic && dnsAnswers(service.address); });
        m_dns->address = found == std::end(kDnsServices) ? "" : found->address;
        m_dns->expires = std::chrono::steady_clock::now() + kDnsChoiceLifetime;
    }
    return m_dns->address;
}

Result<HttpResponse> CurlHttpClient::sendOnce(const HttpRequest& request, const std::stop_token& stop) const
{
    if (const auto valid = validate(request); !valid) {
        return std::unexpected(valid.error());
    }
    quint16 torPort = 0;
    if (request.viaTor) {
        const auto port = m_tor ? m_tor(stop) : fail(ErrorCode::Unavailable, QStringLiteral("Tor is not available"));
        if (!port) {
            return std::unexpected(port.error());
        }
        torPort = *port;
    }
    const bool viaI2p = isI2pHost(request.url.host());
    quint16 i2pPort = 0;
    if (viaI2p) {
        const auto port = m_i2p ? m_i2p(stop) : fail(ErrorCode::Unavailable, QStringLiteral("I2P is not available"));
        if (!port) {
            return std::unexpected(port.error());
        }
        i2pPort = *port;
    }
    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    if (!handle) {
        return fail(ErrorCode::Unavailable, QStringLiteral("libcurl could not start"));
    }
    CURL* curl = handle.get();
    const NetworkOptions options = m_options();
    const bool viaProxy = !request.viaTor && !viaI2p && !request.allowPrivate && !options.proxy.isEmpty();
    const long timeout = long(request.timeout.count() * options.timeoutPercent / 100);
    Transfer transfer{request, stop, curl, !request.viaTor && !viaI2p && !request.allowPrivate && !viaProxy,
                      request.maxBytes > 0 ? request.maxBytes : options.maxBytes};
    transfer.response.url = request.url;
    transfer.meter = m_meter;
    transfer.channel = request.viaTor ? Channel::Tor : viaI2p ? Channel::I2p : request.allowPrivate ? Channel::Local
                       : request.url.scheme() == QLatin1String("https") ? Channel::Https : Channel::Http;
    char message[CURL_ERROR_SIZE] = "";
    const QByteArray address = request.url.toEncoded(QUrl::RemoveFragment | QUrl::RemoveUserInfo);

    const QByteArray agent = options.userAgent.isEmpty() ? QByteArray("meta-search-engine/" MSE_VERSION)
                                                         : options.userAgent.simplified().toLatin1();
    curl_slist* list = nullptr;
    for (auto it = request.headers.cbegin(); it != request.headers.cend(); ++it) {
        const QByteArray line = it.key() + ": " + it.value();
        if (!line.contains('\n') && !line.contains('\r')) {
            list = curl_slist_append(list, line.constData());
        }
    }
    const std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(list, curl_slist_free_all);

    curl_easy_setopt(curl, CURLOPT_URL, address.constData());
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, long(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L); // send() follows them, with checks.
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, long(options.tls13Only ? CURL_SSLVERSION_TLSv1_3 : CURL_SSLVERSION_TLSv1_2));
    static const bool openSsl = QByteArray(curl_version_info(CURLVERSION_NOW)->ssl_version).startsWith("OpenSSL");
    if (openSsl) { // TLS 1.2: only the authenticated ciphers with forward secrecy.
        curl_easy_setopt(curl, CURLOPT_SSL_CIPHER_LIST, "ECDHE+AESGCM:ECDHE+CHACHA20");
    }
    const QByteArray dns = !request.viaTor && !viaProxy && !request.allowPrivate && isPublicName(request.url.host()) ? dnsAddress(options) : QByteArray();
    if (!dns.isEmpty()) {
        curl_easy_setopt(curl, CURLOPT_DOH_URL, dns.constData());
    }
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    if (request.receiver) {
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, std::max(1L, timeout / 1000));
        curl_easy_setopt(curl, CURLOPT_MAX_RECV_SPEED_LARGE, curl_off_t(request.maxSpeed));
    } else {
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, timeout);
        curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    }
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, timeout);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, agent.constData());
    curl_easy_setopt(curl, CURLOPT_IPRESOLVE, long(options.ipVersion == 4   ? CURL_IPRESOLVE_V4
                                                   : options.ipVersion == 6 ? CURL_IPRESOLVE_V6
                                                                            : CURL_IPRESOLVE_WHATEVER));
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, message);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, onBody);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, onHeader);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_OPENSOCKETFUNCTION, onOpenSocket);
    curl_easy_setopt(curl, CURLOPT_OPENSOCKETDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_CLOSESOCKETFUNCTION, onCloseSocket);
    curl_easy_setopt(curl, CURLOPT_CLOSESOCKETDATA, &transfer);

    QByteArray proxy;
    QByteArray isolation;
    if (request.viaTor) {
        proxy = "socks5h://127.0.0.1:" + QByteArray::number(torPort);
        // Tor uses another circuit for each SOCKS user name, so the sources cannot be linked.
        isolation = request.url.host().toUtf8();
        curl_easy_setopt(curl, CURLOPT_PROXYUSERNAME, isolation.constData());
        curl_easy_setopt(curl, CURLOPT_PROXYPASSWORD, "isolate");
    } else if (viaI2p) {
        proxy = "http://127.0.0.1:" + QByteArray::number(i2pPort);
    } else if (viaProxy) {
        proxy = options.proxy.toUtf8();
    }
    // An empty text ignores the proxy variables of the environment: the address check
    // would only see the proxy.
    curl_easy_setopt(curl, CURLOPT_PROXY, proxy.constData());
    // Else the variable no_proxy could send an onion name to the DNS, outside of Tor.
    curl_easy_setopt(curl, CURLOPT_NOPROXY, "");

    curl_easy_setopt(curl, CURLOPT_CERTINFO, request.wantsCertificate ? 1L : 0L);
    if (request.method == "HEAD") {
        curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    } else if (request.method != "GET") {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, curl_off_t(request.body.size()));
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, request.body.constData());
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, request.method.constData());
    }
    const QByteArray user = request.user.toUtf8();
    const QByteArray password = request.password.toUtf8();
    if (!user.isEmpty()) {
        curl_easy_setopt(curl, CURLOPT_HTTPAUTH, long(CURLAUTH_BASIC));
        curl_easy_setopt(curl, CURLOPT_USERNAME, user.constData());
        curl_easy_setopt(curl, CURLOPT_PASSWORD, password.constData());
    }

    QElapsedTimer timer;
    timer.start();
    const CURLcode code = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    std::optional<Error> problem;
    if (code != CURLE_OK) {
        problem = describe(code, transfer, *message ? message : curl_easy_strerror(code));
    }
    if (m_meter) {
        transfer.measure();
        m_meter->add({QDateTime::currentDateTime(), transfer.channel, request.url.host(), problem ? problem->message : QString::number(status),
                      transfer.received + transfer.reading.received, transfer.sent + transfer.reading.sent, timer.elapsed(), problem || status >= 400});
    }
    if (problem) {
        return std::unexpected(std::move(*problem));
    }
    transfer.response.status = int(status);
    if (request.wantsCertificate) {
        curl_certinfo* chain = nullptr;
        if (curl_easy_getinfo(curl, CURLINFO_CERTINFO, &chain) == CURLE_OK && chain && chain->num_of_certs > 0) {
            transfer.response.certificateEnd = certificateEnd(chain->certinfo[0]);
        }
    }
    return std::move(transfer.response);
}

void CachingHttpClient::clear()
{
    const QMutexLocker lock(&m_mutex);
    m_entries.clear();
}

Result<HttpResponse> CachingHttpClient::send(const HttpRequest& request, std::stop_token stop)
{
    if (!stop.stop_possible()) {
        stop = m_closing.get_token();
    }
    if (request.cacheFor.count() <= 0 || !m_options().cache || request.method != "GET" || !request.user.isEmpty()) {
        return m_next.send(request, std::move(stop));
    }
    const QString key = request.url.toString() + (request.viaTor ? QStringLiteral("|tor") : QString());
    const auto now = std::chrono::steady_clock::now();
    {
        const QMutexLocker lock(&m_mutex);
        if (const auto it = m_entries.constFind(key); it != m_entries.cend() && it->expires > now) {
            return it->response;
        }
    }
    auto response = m_next.send(request, std::move(stop));
    if (response && response->status == 200) {
        const QMutexLocker lock(&m_mutex);
        m_entries.removeIf([now](const auto& entry) { return entry.value().expires <= now; });
        if (m_entries.size() >= kMaxCacheEntries) {
            m_entries.erase(m_entries.begin());
        }
        m_entries.insert(key, {now + request.cacheFor, *response});
    }
    return response;
}

} // namespace mse
