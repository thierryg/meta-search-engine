/// Accounts of the sites that have a login page, with a real client and a local site.
#include "TestSupport.h"

using namespace mse;
using namespace mse::testing_support;

namespace {

constexpr char kForm[] = R"(<form action="/search"><input name="q"></form>
    <form method='post' action='/enter?step=1'><input type="hidden" name="token" value="a&amp;b">
    <input name=pseudo type=text><input type="password" name="pass"><input type="checkbox" name="remember"></form>)";
constexpr char kRows[] = R"(<table><tr><th>Name</th></tr>
    <tr><td><a href="/t/1">Big Buck <b>Bunny</b> 4K</a></td><td><a href="/download.php?id=1">get</a></td><td>1,5 GB</td><td class="seeders">12</td></tr>
    <tr><td><a href="/t/2">Something else</a></td></tr>
    <tr><td><a href="/t/3">Bunny</a><a href="magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567">m</a></td><td>700 Mo</td></tr></table>)";

/// Index of torrents that only answers its members.
class AccountTest : public ::testing::Test
{
protected:
    AccountTest()
    {
        source = makeSource("site", SourceKind::Html);
        source.url = server.url().toString() + QStringLiteral("search?q={query}");
        source.auth = QStringLiteral("form");
        source.options = {{QStringLiteral("local"), true}, {QStringLiteral("login"), QJsonObject{{QStringLiteral("page"), QStringLiteral("/login")}}}};
    }

    QByteArray answer(const QByteArray& request)
    {
        const QByteArray path = request.split(' ').value(1);
        if (path == "/login") {
            return LocalServer::reply(form, "Set-Cookie: visit=1; Path=/\r\nSet-Cookie: old=x\r\n");
        }
        if (path == "/enter?step=1") {
            ++logins;
            if (!request.contains("token=a%26b&pseudo=ali%20ce&pass=p%26w&remember=on") || !request.contains("visit=1")) {
                return LocalServer::reply(form);
            }
            return LocalServer::reply({}, "Location: /home\r\nSet-Cookie: session=" + session + "; HttpOnly\r\nSet-Cookie: old=deleted\r\n", "302 Found");
        }
        const bool member = request.contains("session=" + session) && !request.contains("old=");
        if (!member) {
            return path == "/home" ? LocalServer::reply(form) : LocalServer::reply({}, {}, "403 Forbidden");
        }
        return LocalServer::reply(path.startsWith("/search") ? QByteArray(kRows) : QByteArray("welcome"));
    }

    Result<QList<SearchResult>> search(const QString& password = QStringLiteral("p&w"))
    {
        SearchContext context{source, {}, {QStringLiteral("ali ce"), password}, {}};
        context.query.text = QStringLiteral("bunny");
        return factory.create(source.kind)->search(context);
    }

    QByteArray form{kForm};
    QByteArray session{"one"};
    std::atomic<int> logins{0};
    LocalServer server{[this](const QByteArray& request) { return answer(request); }};
    CurlHttpClient http;
    SiteSessions sessions{http};
    QTemporaryDir directory;
    Ed2kEngine ed2k{nullptr, http, [] { return Ed2kOptions{}; }, [](std::stop_token) { return QList<Ed2kServer>(); }, directory.path()};
    DefaultProviderFactory factory{sessions, ed2k};
    Source source;
};

TEST_F(AccountTest, TheSearchSignsInOnce)
{
    const auto results = search();
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 2);
    EXPECT_EQ(results->at(0).title, QStringLiteral("Big Buck Bunny 4K"));
    EXPECT_EQ(results->at(0).url.path(), QStringLiteral("/t/1"));
    EXPECT_EQ(results->at(0).size, qint64(1.5 * 1024 * 1024 * 1024));
    EXPECT_EQ(results->at(0).seeders, 12);
    EXPECT_TRUE(Downloads::isPeerToPeer(Downloads::linkOf(results->at(0)))); // download.php is a torrent.
    EXPECT_EQ(results->at(1).url.scheme(), QStringLiteral("magnet"));
    EXPECT_EQ(results->at(1).size, 700LL * 1024 * 1024);
    EXPECT_TRUE(search());
    EXPECT_EQ(logins, 1);
}

TEST_F(AccountTest, TheDownloadsUseTheSession)
{
    HttpRequest request;
    request.url = server.url(QStringLiteral("/download.php?id=1"));
    EXPECT_FALSE(sessions.fetch(request)); // A local address is refused, except for a known source.
    ASSERT_TRUE(search());
    const auto file = sessions.fetch(request);
    ASSERT_TRUE(file) << errorOf(file);
    EXPECT_EQ(file->body, "welcome");
    sessions.forget(source);
    EXPECT_FALSE(sessions.fetch(request));
}

TEST_F(AccountTest, AnExpiredSessionIsOpenedAgain)
{
    ASSERT_TRUE(search());
    session = "two";
    EXPECT_TRUE(search());
    EXPECT_EQ(logins, 2);
}

TEST_F(AccountTest, AWrongPasswordIsOnlySentOnce)
{
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(search(QStringLiteral("wrong")).error().code, ErrorCode::Auth);
    }
    EXPECT_EQ(logins, 1);
    EXPECT_TRUE(search()); // The user corrected it.
}

TEST_F(AccountTest, ThePasswordStaysOnTheSite)
{
    form.replace("/enter?step=1", "https://elsewhere.example.org/enter");
    EXPECT_EQ(search().error().code, ErrorCode::Blocked);
    form = QByteArray(kForm).replace("method='post'", "method='get'");
    EXPECT_EQ(search().error().code, ErrorCode::Blocked);
    source.options[QStringLiteral("login")] = QJsonObject{{QStringLiteral("page"), QStringLiteral("https://elsewhere.example.org/login")}};
    EXPECT_EQ(search().error().code, ErrorCode::Blocked);
    EXPECT_EQ(logins, 0);
}

TEST_F(AccountTest, ACaptchaIsReported)
{
    form.replace("</form>", "<div class=\"g-recaptcha\"></div></form>");
    EXPECT_EQ(search().error().code, ErrorCode::Unavailable);
    form = "no form";
    EXPECT_EQ(search().error().code, ErrorCode::Format);
    EXPECT_EQ(logins, 0);
}

TEST(MagnetRedirectionTest, TheCallerReceivesTheLink)
{
    LocalServer server([](const QByteArray&) { return LocalServer::reply({}, "Location: magnet:?xt=urn:btih:00\r\n", "302 Found"); });
    CurlHttpClient http;
    HttpRequest request;
    request.url = server.url();
    request.allowPrivate = true;
    const auto response = http.send(request, {});
    ASSERT_TRUE(response) << errorOf(response);
    EXPECT_EQ(response->headers.value("location"), "magnet:?xt=urn:btih:00");
}

TEST(AccountServicesTest, TheAccountIsStoredAndTested)
{
    QTemporaryDir directory;
    LocalServer server([](const QByteArray& request) {
        return request.contains("Authorization: Basic dTpw\r\n") ? LocalServer::reply("<tr><a href='/linux.torrent'></a><a href='/1'>linux</a></tr>")
                                                                  : LocalServer::reply({}, {}, "401 Unauthorized");
    });
    Services services(Paths{directory.filePath(QStringLiteral("c")), directory.filePath(QStringLiteral("d"))},
                      Services::Dependencies{std::make_unique<CurlHttpClient>(), std::make_unique<MemorySecretStore>(), nullptr, nullptr, nullptr, nullptr, {}});
    Source source = makeSource("site", SourceKind::Html);
    source.url = server.url().toString() + QStringLiteral("?q={query}");
    source.auth = QStringLiteral("basic");
    source.options = {{QStringLiteral("local"), true}};
    EXPECT_EQ(services.checkAccount(source).error().code, ErrorCode::Auth);
    ASSERT_TRUE(services.setAccount(source, {QStringLiteral("u"), QStringLiteral("p")}));
    EXPECT_TRUE(services.checkAccount(source));
    ASSERT_TRUE(services.setAccount(source, {QStringLiteral("u"), QStringLiteral("bad")}));
    EXPECT_EQ(services.checkAccount(source).error().code, ErrorCode::Auth);
}

} // namespace
