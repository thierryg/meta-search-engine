#include "core/SiteSessions.h"

#include "core/Provider.h"

#include <QCryptographicHash>
#include <QRegularExpression>

namespace mse {
namespace {

constexpr int kMaxSteps = 6;
constexpr qsizetype kMaxCookies = 50;
constexpr qsizetype kMaxCookieSize = 4096;

using Cookies = QMap<QByteArray, QByteArray>;

QRegularExpression expression(const char* pattern)
{
    return QRegularExpression(QLatin1String(pattern), QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
}

QString originOf(const QUrl& url)
{
    const int port = url.port(url.scheme() == QLatin1String("https") ? 443 : 80);
    return QStringLiteral("%1://%2:%3").arg(url.scheme(), url.host()).arg(port);
}

/// Value of an attribute, with or without quotes. Null when it is missing.
QString attribute(const QString& tag, const char* name)
{
    const QRegularExpression pattern(QStringLiteral("\\s%1\\s*=\\s*(?|\"([^\"]*)\"|'([^']*)'|([^\\s\"'>]+))").arg(QLatin1String(name)),
                                     QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(tag);
    return match.hasMatch() ? plainText(match.captured(1)) : QString();
}

/// The form that contains a password field, or an empty text.
QString loginForm(const QString& html)
{
    static const QRegularExpression form = expression("<form\\b.*?</form>");
    static const QRegularExpression password = expression("<input\\b[^>]*\\btype\\s*=\\s*[\"']?password");
    for (auto it = form.globalMatch(html); it.hasNext();) {
        if (const QString block = it.next().captured(); password.match(block).hasMatch()) {
            return block;
        }
    }
    return {};
}

bool needsHuman(const HttpResponse& response, const QString& form)
{
    static const QRegularExpression widget = expression("g-recaptcha|h-captcha|cf-turnstile|captcha");
    return response.headers.contains("cf-mitigated") || widget.match(form).hasMatch();
}

void store(Cookies& cookies, const HttpResponse& response)
{
    for (const QByteArray& line : response.headers.value("set-cookie").split('\n')) {
        const QByteArray pair = line.split(';').first().trimmed();
        const auto equal = pair.indexOf('=');
        if (equal <= 0 || pair.size() > kMaxCookieSize) {
            continue;
        }
        const QByteArray value = pair.mid(equal + 1);
        const QByteArray rules = line.toLower().replace(' ', "");
        if (value.isEmpty() || value == "deleted" || rules.contains(";max-age=0") || rules.contains(";max-age=-")) {
            cookies.remove(pair.left(equal));
        } else if (cookies.size() < kMaxCookies) {
            cookies[pair.left(equal)] = value;
        }
    }
}

QByteArray headerOf(const Cookies& cookies)
{
    QByteArray header;
    for (auto it = cookies.cbegin(); it != cookies.cend(); ++it) {
        header += (header.isEmpty() ? "" : "; ") + it.key() + '=' + it.value();
    }
    return header;
}

/// One conversation with the site. It never leaves the origin of the source: neither the password
/// nor the cookies can reach another server.
class Login
{
public:
    Login(HttpClient& http, const Source& source, const std::stop_token& stop) : m_http(http), m_source(source), m_stop(stop) {}

    Result<QByteArray> run(const Credentials& credentials)
    {
        const QUrl site(m_source.url.section(u'{', 0, 0));
        const QString page = m_source.options[QStringLiteral("login")].toObject()[QStringLiteral("page")].toString();
        m_origin = originOf(site);
        const auto first = request("GET", site.resolved(QUrl(page.isEmpty() ? QStringLiteral("/") : page)), {});
        if (!first) {
            return std::unexpected(first.error());
        }
        const QString form = loginForm(QString::fromUtf8(first->body));
        if (needsHuman(*first, form)) {
            return fail(ErrorCode::Unavailable, QStringLiteral("%1 asks for a CAPTCHA: a program cannot sign in").arg(m_source.name));
        }
        if (const auto accepted = checkStatus(first, {}); !accepted && form.isEmpty()) {
            return std::unexpected(accepted.error());
        }
        if (form.isEmpty()) {
            return fail(ErrorCode::Format, QStringLiteral("%1 has no login form on this page: verify the address of its login page").arg(m_source.name));
        }
        const QString tag = form.section(u'>', 0, 0);
        if (attribute(tag, "method").compare(QLatin1String("post"), Qt::CaseInsensitive) != 0) { // The password would be in the address.
            return fail(ErrorCode::Blocked, QStringLiteral("The login form of %1 is not secure").arg(m_source.name));
        }
        const QString action = attribute(tag, "action");
        const auto last = request("POST", action.isEmpty() ? first->url : first->url.resolved(QUrl(action)), fields(form, credentials));
        if (!last) {
            return std::unexpected(last.error());
        }
        const QString html = QString::fromUtf8(last->body);
        if (needsHuman(*last, loginForm(html))) {
            return fail(ErrorCode::Unavailable, QStringLiteral("%1 asks for a CAPTCHA: a program cannot sign in").arg(m_source.name));
        }
        static const QRegularExpression code = expression("<input\\b[^>]*\\bname\\s*=\\s*[\"']?[^\"'\\s>]*(?:otp|2fa|two.?factor)");
        if (code.match(html).hasMatch()) {
            return fail(ErrorCode::Unavailable, QStringLiteral("%1 asks for a second factor: a program cannot sign in").arg(m_source.name));
        }
        if (SiteSessions::isSignedOut(*last) || m_cookies.isEmpty()) {
            return fail(ErrorCode::Auth, QStringLiteral("%1 refused the user name or the password").arg(m_source.name));
        }
        if (const auto accepted = checkStatus(last, {}); !accepted) {
            return std::unexpected(accepted.error());
        }
        return headerOf(m_cookies);
    }

private:
    Result<HttpResponse> request(const QByteArray& method, QUrl url, const QByteArray& body)
    {
        HttpRequest request;
        request.method = method;
        request.body = body;
        request.timeout = std::chrono::seconds(m_source.timeout);
        request.viaTor = m_source.isOnion();
        request.allowPrivate = m_source.isLocal();
        request.redirects = false; // The cookies of each step are needed.
        for (int step = 0; step < kMaxSteps; ++step) {
            if (originOf(url) != m_origin) {
                return fail(ErrorCode::Blocked, QStringLiteral("%1 sends the login to %2: verify its address").arg(m_source.name, url.host()));
            }
            request.url = url;
            request.headers.clear();
            if (request.method == "POST") {
                request.headers["Content-Type"] = "application/x-www-form-urlencoded";
                request.headers["Origin"] = url.toEncoded(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment);
                request.headers["Referer"] = url.toEncoded(QUrl::RemoveQuery | QUrl::RemoveFragment);
            }
            if (!m_cookies.isEmpty()) {
                request.headers["Cookie"] = headerOf(m_cookies);
            }
            auto response = m_http.send(request, m_stop);
            if (!response) {
                return response;
            }
            store(m_cookies, *response);
            const QByteArray location = response->headers.value("location");
            if (response->status < 301 || response->status > 308 || location.isEmpty()) {
                return response;
            }
            url = url.resolved(QUrl::fromEncoded(location));
            if (response->status <= 303) {
                request.method = "GET";
                request.body.clear();
            }
        }
        return fail(ErrorCode::Network, QStringLiteral("%1 redirects too many times").arg(m_source.name));
    }

    /// Content of the form: the hidden fields, the account, and the box "remember me".
    static QByteArray fields(const QString& form, const Credentials& credentials)
    {
        static const QRegularExpression input = expression("<input\\b[^>]*>");
        QByteArray body;
        bool hasUser = false;
        const auto add = [&body](const QString& name, const QString& value) {
            body += (body.isEmpty() ? "" : "&") + QUrl::toPercentEncoding(name) + '=' + QUrl::toPercentEncoding(value);
        };
        for (auto it = input.globalMatch(form); it.hasNext();) {
            const QString tag = it.next().captured();
            const QString name = attribute(tag, "name");
            const QString type = attribute(tag, "type").toLower();
            const QString value = attribute(tag, "value");
            if (name.isEmpty()) {
                continue;
            }
            if (type == QLatin1String("password")) {
                add(name, credentials.password);
            } else if (type == QLatin1String("hidden") || type == QLatin1String("submit")) {
                add(name, value);
            } else if (type == QLatin1String("checkbox")) {
                add(name, value.isEmpty() ? QStringLiteral("on") : value);
            } else if (!hasUser && (type.isEmpty() || type == QLatin1String("text") || type == QLatin1String("email"))) {
                hasUser = true;
                add(name, credentials.user);
            }
        }
        return body;
    }

    HttpClient& m_http;
    const Source& m_source;
    std::stop_token m_stop;
    QString m_origin;
    Cookies m_cookies;
};

} // namespace

std::shared_ptr<SiteSessions::Session> SiteSessions::session(const QUrl& url, bool create)
{
    const QMutexLocker lock(&m_mutex);
    const QString origin = originOf(url);
    if (create && !m_sessions.contains(origin)) {
        m_sessions[origin] = std::make_shared<Session>();
    }
    return m_sessions.value(origin);
}

Result<HttpResponse> SiteSessions::send(const HttpRequest& request, std::stop_token stop)
{
    const auto known = session(request.url, false);
    if (!known) {
        return m_next.send(request, std::move(stop));
    }
    HttpRequest complete = request;
    {
        const QMutexLocker lock(&known->mutex);
        complete.allowPrivate = request.allowPrivate || known->local;
        if (!known->cookies.isEmpty() && !request.headers.contains("Cookie")) {
            complete.headers["Cookie"] = known->cookies;
            complete.cacheFor = {}; // The page belongs to an account.
        }
        if (!known->authorization.isEmpty() && request.user.isEmpty() && !request.headers.contains("Authorization")) {
            complete.headers["Authorization"] = known->authorization;
            complete.cacheFor = {};
        }
    }
    return m_next.send(complete, std::move(stop));
}

Status SiteSessions::signIn(const Source& source, const Credentials& credentials, const std::stop_token& stop, bool again)
{
    const QByteArray account = QCryptographicHash::hash((credentials.user + u'\n' + credentials.password).toUtf8(), QCryptographicHash::Sha256);
    const auto entry = session(QUrl(source.url.section(u'{', 0, 0)), true);
    const QMutexLocker lock(&entry->mutex);
    if (!again && entry->account == account && (!entry->refusal || !entry->cookies.isEmpty())) {
        return entry->refusal;
    }
    entry->cookies.clear();
    entry->account = account;
    auto cookies = Login(m_next, source, stop).run(credentials);
    entry->refusal = cookies || cookies.error().code != ErrorCode::Auth ? Status{} : std::unexpected(cookies.error());
    if (!cookies) {
        return std::unexpected(cookies.error());
    }
    entry->cookies = std::move(*cookies);
    entry->local = source.isLocal();
    return {};
}

void SiteSessions::remember(const Source& source, const QByteArray& authorization)
{
    const auto entry = session(QUrl(source.url.section(u'{', 0, 0)), true);
    const QMutexLocker lock(&entry->mutex);
    entry->authorization = authorization;
    entry->local = source.isLocal();
}

void SiteSessions::forget(const Source& source)
{
    const QMutexLocker lock(&m_mutex);
    m_sessions.remove(originOf(QUrl(source.url.section(u'{', 0, 0))));
}

void SiteSessions::clear()
{
    const QMutexLocker lock(&m_mutex);
    m_sessions.clear();
}

bool SiteSessions::isSignedOut(const HttpResponse& response)
{
    return response.status == 401 || response.status == 403 || !loginForm(QString::fromUtf8(response.body)).isEmpty();
}

} // namespace mse
