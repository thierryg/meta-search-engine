/// @file SiteSessions.h
/// Accounts of the websites that have a login page.
#pragma once

#include "core/Http.h"
#include "core/SecretStore.h"
#include "core/Source.h"

namespace mse {

/// Decorator that adds the session of each site to its requests, so that a torrent file is
/// downloaded with the account used by the search. The sessions stay in memory and only go to
/// the origin (scheme, host and port) that opened them. Thread-safe.
class SiteSessions final : public HttpClient
{
public:
    explicit SiteSessions(HttpClient& next) : m_next(next) {}

    [[nodiscard]] Result<HttpResponse> send(const HttpRequest& request, std::stop_token stop) override;

    /// Fills in the login form of the site, unless a session is already open. `options.login` can
    /// contain the address of its page. A refusal is remembered: repeated attempts with a wrong
    /// password could block the account. `again` ignores what is remembered.
    [[nodiscard]] Status signIn(const Source& source, const Credentials& credentials, const std::stop_token& stop, bool again = false);
    /// Remembers the header of an account without a login page, and the access to a local service.
    void remember(const Source& source, const QByteArray& authorization);
    void forget(const Source& source);
    void clear();

    /// True for an answer that asks for an account instead of giving the page.
    [[nodiscard]] static bool isSignedOut(const HttpResponse& response);

private:
    struct Session
    {
        QMutex mutex; ///< One login at a time for a site.
        QByteArray account; ///< Digest of the credentials.
        QByteArray cookies;
        QByteArray authorization;
        bool local{false};
        Status refusal;
    };

    [[nodiscard]] std::shared_ptr<Session> session(const QUrl& url, bool create);

    HttpClient& m_next;
    QMutex m_mutex; ///< Protects m_sessions.
    QMap<QString, std::shared_ptr<Session>> m_sessions;
};

} // namespace mse
