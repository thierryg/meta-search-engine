#include "core/Hyphanet.h"

#include "core/AddressPolicy.h"

#include <QRegularExpression>
#include <QSet>

namespace mse {
namespace {

/// The node waits for the page instead of showing its progress, except for the browsers.
constexpr char kAgent[] = "meta-search-engine";

} // namespace

Result<HttpResponse> HyphanetClient::request(const QString& path, std::chrono::milliseconds timeout, std::stop_token stop)
{
    HyphanetOptions options = m_options();
    if (!options.enabled) {
        return fail(ErrorCode::Unavailable, QStringLiteral("Enable Hyphanet in the settings first"));
    }
    if (m_node) {
        const auto node = m_node(stop);
        if (!node) {
            return std::unexpected(node.error());
        }
        options.node = *node;
    }
    const QString host = options.node.host();
    if (host.isEmpty() || !options.node.scheme().startsWith(QLatin1String("http"))) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("The address of the Hyphanet node is invalid"));
    }
    // On another computer, the keys that the user reads would cross the network in clear.
    if (host != QLatin1String("localhost") && !host.startsWith(QLatin1String("127.")) && host != QLatin1String("::1") && options.node.scheme() != QLatin1String("https")) {
        return fail(ErrorCode::Blocked, QStringLiteral("A Hyphanet node on another computer needs https"));
    }
    HttpRequest order;
    order.url = QUrl(options.node.adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::StripTrailingSlash).toString() + path);
    order.allowPrivate = true;
    order.timeout = timeout;
    order.maxBytes = qint64{options.maxMiB} * 1024 * 1024;
    order.headers["User-Agent"] = kAgent;
    auto response = m_http.fetch(order, std::move(stop));
    if (!response && response.error().code == ErrorCode::Network) {
        return fail(ErrorCode::Unavailable, QStringLiteral("The Hyphanet node does not answer at %1. Start Hyphanet first").arg(options.node.toString()));
    }
    return response;
}

Result<QString> HyphanetClient::version(std::stop_token stop)
{
    const auto page = request(QStringLiteral("/"), std::chrono::seconds(10), std::move(stop));
    if (!page) {
        return std::unexpected(page.error());
    }
    static const QRegularExpression title(QStringLiteral("<title>([^<]*)</title>"), QRegularExpression::CaseInsensitiveOption);
    const QString text = QString::fromUtf8(page->body);
    if (!text.contains(QLatin1String("freenet"), Qt::CaseInsensitive) && !text.contains(QLatin1String("hyphanet"), Qt::CaseInsensitive)) {
        return fail(ErrorCode::Format, QStringLiteral("Another program answers at the address of the Hyphanet node"));
    }
    return plainText(title.match(text).captured(1));
}

Result<HttpResponse> HyphanetClient::fetch(const QString& key, std::stop_token stop)
{
    if (!isHyphanetKey(key)) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("a key such as USK@... is expected"));
    }
    const HyphanetOptions options = m_options();
    return request(u'/' + key + QStringLiteral("?max-size=%1").arg(qint64{options.maxMiB} * 1024 * 1024), options.timeout, std::move(stop));
}

Result<QList<SearchResult>> HyphanetProvider::search(const SearchContext& context)
{
    const auto page = m_client.fetch(context.source.url, context.stop);
    if (!page) {
        return std::unexpected(page.error());
    }
    const QString html = QString::fromUtf8(page->body);
    static const QRegularExpression anchor(QStringLiteral("<a\\b[^>]*\\bhref=\"([^\"]+)\"[^>]*>(.*?)</a>"),
                                           QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression number(QStringLiteral("/-?\\d+(/|$).*"));
    QList<QRegularExpressionMatch> anchors;
    for (auto it = anchor.globalMatch(html); it.hasNext();) {
        anchors.append(it.next());
    }
    const auto words = context.query.text.split(u' ', Qt::SkipEmptyParts);
    QSet<QString> known;
    QList<SearchResult> results;
    for (qsizetype i = 0; i < anchors.size() && results.size() < context.query.limit; ++i) {
        const QUrl url = page->url.resolved(QUrl(anchors[i].captured(1).replace(QLatin1String("&amp;"), QLatin1String("&"))));
        const QString key = url.path().mid(1);
        // Another edition of the same site is the same result.
        const QString site = QString(key).remove(number);
        if (url.host() != page->url.host() || !isHyphanetKey(key) || known.contains(site)) {
            continue;
        }
        SearchResult result;
        const QString name = site.section(u'/', 1, 1);
        result.title = plainText(anchors[i].captured(2)).simplified();
        result.title = result.title.isEmpty() ? name : result.title;
        result.url = url;
        // The description, when there is one, is between two links.
        const qsizetype end = i + 1 < anchors.size() ? anchors[i + 1].capturedStart() : html.size();
        result.summary = plainText(html.mid(anchors[i].capturedEnd(), std::min<qsizetype>(end - anchors[i].capturedEnd(), 2000))).simplified();
        const QString content = result.title + u' ' + name + u' ' + result.summary;
        const bool matches = std::ranges::all_of(words, [&content](const QString& word) { return content.contains(word, Qt::CaseInsensitive); });
        if (matches && completeResult(context, page->url, result)) {
            known.insert(site);
            result.site = name;
            result.position = int(results.size());
            results.append(std::move(result));
        }
    }
    return results;
}

} // namespace mse
