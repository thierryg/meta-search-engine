/// @file Http.h
/// Interface of the HTTP client. The providers depend on it, not on libcurl.
#pragma once

#include "core/Result.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QMap>
#include <QMutex>
#include <QUrl>

#include <chrono>
#include <functional>
#include <memory>
#include <stop_token>

struct curl_slist;

namespace mse {

class TrafficMeter;

struct HttpResponse
{
    int status{0};
    QUrl url; ///< Final address, after the redirections.
    QMap<QByteArray, QByteArray> headers; ///< Names in lower case.
    QByteArray body;
    QDateTime certificateEnd{}; ///< End of the certificate of the server, when the request asks for it.
};

struct HttpRequest
{
    /// Receives the body of a successful answer, piece by piece. Returns false to stop.
    using Receiver = std::function<bool(const HttpResponse& head, const char* data, qsizetype size)>;

    QByteArray method{"GET"};
    QUrl url;
    QMap<QByteArray, QByteArray> headers;
    QByteArray body;
    QString user; ///< Basic authentication, when not empty.
    QString password;
    std::chrono::milliseconds timeout{15000};
    qint64 maxBytes{0};               ///< A larger answer is an error; 0 for the general limit.
    bool viaTor{false};               ///< Uses the SOCKS proxy, which also resolves the name.
    bool allowPrivate{false};         ///< Accepts addresses of the local network.
    bool redirects{true};             ///< Follows the redirections, with checks.
    std::chrono::seconds cacheFor{0}; ///< Used by CachingHttpClient.
    /// For the large files: without a limit of size, and with a limit of time for the
    /// connection and the silences only.
    Receiver receiver;
    qint64 maxSpeed{0}; ///< Bytes per second; 0 for no limit.
    bool wantsCertificate{false}; ///< Fills HttpResponse::certificateEnd.
};

/// Strategy for sending a request. Implementations are thread-safe and blocking.
class HttpClient
{
public:
    HttpClient() = default;
    HttpClient(const HttpClient&) = delete;
    HttpClient& operator=(const HttpClient&) = delete;
    virtual ~HttpClient() = default;

    /// Returns the answer, whatever its HTTP status is.
    [[nodiscard]] virtual Result<HttpResponse> send(const HttpRequest& request, std::stop_token stop) = 0;

    /// Like send(), but a status outside of 200-299 is an error.
    [[nodiscard]] Result<HttpResponse> fetch(const HttpRequest& request, std::stop_token stop = {});
};

/// Reads the end of validity in the description of a certificate by libcurl.
[[nodiscard]] QDateTime certificateEnd(const curl_slist* certificate);
/// Error when the request failed, or when its status is outside of 200-299.
[[nodiscard]] Status checkStatus(const Result<HttpResponse>& response, const HttpRequest& request);

/// Preferences that apply to every request.
struct NetworkOptions
{
    bool torForEverything{false}; ///< Except for the local programs.
    QString proxy;                ///< Empty for a direct connection.
    QString userAgent;
    int ipVersion{0}; ///< 0 for any, 4 or 6.
    bool tls13Only{false};
    bool httpsOnly{false};
    QString dns; ///< Service of DNS over HTTPS: dns4eu, cloudflare, fdn or auto. Else the one of the system.
    bool cache{true};
    int timeoutPercent{100};
    qint64 maxBytes{16 * 1024 * 1024};
};
using NetworkOptionsProvider = std::function<NetworkOptions()>;

/// Gives the local port of the proxy of Tor (SOCKS) or of I2P (HTTP). May wait until the
/// connection is ready.
using TorPortProvider = std::function<Result<quint16>(const std::stop_token& stop)>;
using I2pPortProvider = TorPortProvider;

/// Implementation on libcurl. Security rules:
/// - only http and https, certificates always verified;
/// - the address of each direct connection is checked, which defeats DNS rebinding;
/// - an address without encryption is first tried with https;
/// - the names are resolved through an encrypted DNS, when the settings ask for it;
/// - a redirection cannot leave https, and loses the credentials on another host;
/// - an onion name never reaches the regular DNS (RFC 7686), nor a name of I2P;
/// - a page of I2P cannot lead to the regular web, which would see the address of the user.
class CurlHttpClient final : public HttpClient
{
public:
    explicit CurlHttpClient(NetworkOptionsProvider options = [] { return NetworkOptions{}; }, TorPortProvider tor = {}, I2pPortProvider i2p = {},
                            TrafficMeter* meter = nullptr);

    [[nodiscard]] Result<HttpResponse> send(const HttpRequest& request, std::stop_token stop) override;

private:
    [[nodiscard]] Result<HttpResponse> sendOnce(const HttpRequest& request, const std::stop_token& stop) const;
    /// Tries https when the address does not ask for it.
    [[nodiscard]] Result<HttpResponse> sendSecurely(const HttpRequest& request, const std::stop_token& stop) const;
    [[nodiscard]] Result<HttpResponse> sendToI2p(const HttpRequest& request, const std::stop_token& stop) const;
    /// Address of the encrypted DNS. Empty for the DNS of the system.
    [[nodiscard]] QByteArray dnsAddress(const NetworkOptions& options) const;

    /// Service that answered to the last test, for the automatic choice.
    struct DnsChoice
    {
        QMutex mutex;
        QByteArray address;
        std::chrono::steady_clock::time_point expires;
    };

    NetworkOptionsProvider m_options;
    std::unique_ptr<DnsChoice> m_dns{std::make_unique<DnsChoice>()};
    TorPortProvider m_tor;
    I2pPortProvider m_i2p;
    TrafficMeter* m_meter; ///< Can be null.
};

/// Decorator that remembers successful GET answers for HttpRequest::cacheFor. It also ends the
/// requests that nobody can cancel, when the program closes.
class CachingHttpClient final : public HttpClient
{
public:
    explicit CachingHttpClient(HttpClient& next, NetworkOptionsProvider options = [] { return NetworkOptions{}; })
        : m_next(next), m_options(std::move(options))
    {
    }

    [[nodiscard]] Result<HttpResponse> send(const HttpRequest& request, std::stop_token stop) override;
    void clear();
    /// Cancels the requests sent without a stop token, and the future ones.
    void close() { m_closing.request_stop(); }

private:
    struct Entry
    {
        std::chrono::steady_clock::time_point expires;
        HttpResponse response;
    };

    HttpClient& m_next;
    NetworkOptionsProvider m_options;
    QMutex m_mutex;
    QMap<QString, Entry> m_entries;
    std::stop_source m_closing;
};

} // namespace mse
