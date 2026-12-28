/// @file Capsule.h
/// Gemini and Gopher, two small networks of text next to the web.
#pragma once

#include "core/Http.h"
#include "core/Provider.h"

namespace mse {

class TrafficMeter;

/// True for the addresses gemini:// and gopher://.
[[nodiscard]] bool isCapsule(const QUrl& url);

/// One exchange: opens a connection, sends the request and reads until the end.
struct CapsuleExchange
{
    QUrl url;
    QByteArray request;
    std::chrono::milliseconds timeout{15000};
};
struct CapsuleReply
{
    QByteArray data;
    QByteArray certificate; ///< SHA-256 of the certificate, for Gemini.
    QDateTime certificateEnd;
};
using CapsuleTransport = std::function<Result<CapsuleReply>(const CapsuleExchange&, const std::stop_token&)>;

/// Transport on libcurl, with the rules of CurlHttpClient: no private address, and Tor when
/// everything must go through it.
[[nodiscard]] CapsuleTransport createCapsuleTransport(NetworkOptionsProvider options, TorPortProvider tor, TrafficMeter* meter);

/// Reads the pages. The certificates of Gemini are not signed by an authority: the first one of a
/// site is remembered, and another one is refused until the end of the first.
class CapsuleClient
{
public:
    CapsuleClient(CapsuleTransport transport, QString pinFile);

    /// The header "content-type" of the answer is "text/gemini" or "text/gopher-menu" for a page
    /// with links. Follows the redirections of Gemini. Thread-safe.
    [[nodiscard]] Result<HttpResponse> fetch(const QUrl& url, const std::stop_token& stop = {}, std::chrono::milliseconds timeout = std::chrono::seconds(15));

private:
    [[nodiscard]] Status verify(const QString& host, const CapsuleReply& reply);

    CapsuleTransport m_transport;
    QString m_file;
    QMutex m_mutex;
};

struct CapsuleLink
{
    QUrl url;
    QString text;
    QString summary; ///< Quotations that follow a link of Gemini.
};
[[nodiscard]] QList<CapsuleLink> capsuleLinks(const HttpResponse& page);
/// Page for the reader of the program.
[[nodiscard]] QString capsuleHtml(const HttpResponse& page);

/// Search engines of these networks. Each link to another site is a result.
class CapsuleProvider final : public SearchProvider
{
public:
    explicit CapsuleProvider(CapsuleClient& client) : m_client(client) {}

    [[nodiscard]] Result<QList<SearchResult>> search(const SearchContext& context) override;

private:
    CapsuleClient& m_client;
};

} // namespace mse
