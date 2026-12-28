/// Real HTTP client on the loopback interface, cache, domains and external programs.
#include "TestSupport.h"

using namespace ::testing;
using namespace mse;
using namespace mse::testing_support;
using namespace std::chrono_literals;

namespace {

HttpRequest localRequest(const QUrl& url)
{
    HttpRequest request;
    request.url = url;
    request.allowPrivate = true;
    request.timeout = 3s;
    return request;
}

} // namespace

// ---- CurlHttpClient -----------------------------------------------------------------------------------------

TEST(CurlHttpClientTest, ReturnsTheAnswer)
{
    QByteArray received;
    LocalServer server([&](const QByteArray& request) {
        received = request;
        return LocalServer::reply("hello", "X-Test: 1\r\nX-Test: 2\r\n");
    });
    CurlHttpClient client;
    auto request = localRequest(server.url(QStringLiteral("/a?b=c d")));
    request.headers["X-Ask"] = "yes";
    request.headers["X-Attack"] = "a\r\nInjected: 1";
    request.user = QStringLiteral("bob");
    request.password = QStringLiteral("pa:ss");
    const auto response = client.send(request, {});
    ASSERT_TRUE(response) << errorOf(response);
    EXPECT_EQ(response->status, 200);
    EXPECT_EQ(response->body, "hello");
    EXPECT_EQ(response->headers["x-test"], "1\n2");
    EXPECT_TRUE(received.startsWith("GET /a?b=c%20d HTTP/1.1\r\n")) << received.toStdString();
    EXPECT_TRUE(received.contains("X-Ask: yes\r\n"));
    EXPECT_FALSE(received.contains("Injected"));
    EXPECT_TRUE(received.contains("Authorization: Basic " + QByteArray("bob:pa:ss").toBase64()));
    EXPECT_TRUE(received.contains("User-Agent: meta-search-engine/"));
}

TEST(CurlHttpClientTest, SendsAForm)
{
    QByteArray received;
    LocalServer server([&](const QByteArray& request) {
        received = request;
        return LocalServer::reply("ok");
    });
    CurlHttpClient client;
    auto request = localRequest(server.url());
    request.method = "POST";
    request.body = "a=1&b=2";
    ASSERT_TRUE(client.send(request, {}));
    EXPECT_TRUE(received.startsWith("POST / "));
    EXPECT_TRUE(received.endsWith("\r\n\r\na=1&b=2"));
}

TEST(CurlHttpClientTest, AnErrorStatusIsAnErrorForFetchOnly)
{
    LocalServer server([](const QByteArray& request) {
        return request.startsWith("GET /auth") ? LocalServer::reply("", {}, "403 Forbidden") : LocalServer::reply("", {}, "404 Not Found");
    });
    CurlHttpClient client;
    EXPECT_EQ(client.send(localRequest(server.url()), {})->status, 404);
    EXPECT_EQ(client.fetch(localRequest(server.url())).error().code, ErrorCode::Network);
    EXPECT_EQ(client.fetch(localRequest(server.url(QStringLiteral("/auth")))).error().code, ErrorCode::Auth);
}

TEST(CurlHttpClientTest, PrivateAddressesAreBlockedAfterTheResolution)
{
    LocalServer server([](const QByteArray&) { return LocalServer::reply("secret"); });
    CurlHttpClient client;
    for (const char* host : {"127.0.0.1", "localhost", "[::1]"}) { // "localhost" goes through the resolver.
        auto request = localRequest(QUrl(QStringLiteral("http://%1:%2/").arg(QLatin1String(host)).arg(server.port())));
        request.allowPrivate = false;
        const auto response = client.send(request, {});
        ASSERT_FALSE(response) << host;
        EXPECT_EQ(response.error().code, ErrorCode::Blocked) << host << ": " << errorOf(response);
    }
    EXPECT_EQ(server.requests(), 0);
}

TEST(CurlHttpClientTest, FollowsRedirectionsWithoutTheCredentials)
{
    QByteArray received;
    LocalServer target([&](const QByteArray& request) {
        received = request;
        return LocalServer::reply("end");
    });
    LocalServer origin([&](const QByteArray&) {
        return LocalServer::reply("", "Location: " + target.url(QStringLiteral("/new")).toEncoded() + "\r\n", "302 Found");
    });
    CurlHttpClient client;
    auto request = localRequest(origin.url());
    request.user = QStringLiteral("bob");
    request.password = QStringLiteral("secret");
    request.headers["Cookie"] = "id=1";
    request.headers["Authorization"] = "Bearer key";
    const auto response = client.send(request, {});
    ASSERT_TRUE(response) << errorOf(response);
    EXPECT_EQ(response->body, "end");
    EXPECT_EQ(response->url, target.url(QStringLiteral("/new")));
    EXPECT_FALSE(received.contains("Authorization"));
    EXPECT_FALSE(received.contains("Cookie"));
}

TEST(CurlHttpClientTest, ARedirectionCannotLeaveHttp)
{
    LocalServer server([](const QByteArray&) { return LocalServer::reply("", "Location: file:///etc/passwd\r\n", "302 Found"); });
    CurlHttpClient client;
    EXPECT_EQ(client.send(localRequest(server.url()), {}).error().code, ErrorCode::InvalidArgument);
}

TEST(CurlHttpClientTest, EndlessRedirectionsStop)
{
    LocalServer server([](const QByteArray&) { return LocalServer::reply("", "Location: /again\r\n", "301 Moved"); });
    CurlHttpClient client;
    EXPECT_EQ(client.send(localRequest(server.url()), {}).error().code, ErrorCode::Network);
    EXPECT_EQ(server.requests(), 6);
}

TEST(CurlHttpClientTest, LargeAnswersAreRefused)
{
    LocalServer server([](const QByteArray&) { return LocalServer::reply(QByteArray(5000, 'x')); });
    CurlHttpClient client;
    auto request = localRequest(server.url());
    request.maxBytes = 4999;
    EXPECT_EQ(client.send(request, {}).error().code, ErrorCode::Format);
    request.maxBytes = 5000;
    EXPECT_TRUE(client.send(request, {}));
}

TEST(CurlHttpClientTest, StopsOnTimeoutAndOnRequest)
{
    LocalServer server([](const QByteArray&) {
        QThread::msleep(900);
        return LocalServer::reply("late");
    });
    CurlHttpClient client;
    auto request = localRequest(server.url());
    request.timeout = 200ms;
    EXPECT_EQ(client.send(request, {}).error().code, ErrorCode::Timeout);
    std::stop_source stop;
    stop.request_stop();
    request.timeout = 5s;
    EXPECT_EQ(client.send(request, stop.get_token()).error().code, ErrorCode::Cancelled);
}

TEST(CurlHttpClientTest, InvalidAddressesAreRefused)
{
    CurlHttpClient client;
    for (const char* url : {"", "ftp://example.org/", "file:///etc/passwd", "gopher://a.org/", "https://", "relative"}) {
        EXPECT_EQ(client.send(localRequest(QUrl(QLatin1String(url))), {}).error().code, ErrorCode::InvalidArgument) << url;
    }
}

TEST(CurlHttpClientTest, AnOnionNameNeverLeavesTor)
{
    CurlHttpClient client([] { return NetworkOptions{}; }, [](const std::stop_token&) -> Result<quint16> { return quint16{1}; }); // Nothing listens there.
    HttpRequest request;
    request.url = QUrl(QStringLiteral("http://%1/").arg(QLatin1String(kOnion)));
    EXPECT_EQ(client.send(request, {}).error().code, ErrorCode::Blocked);
    request.viaTor = true;
    EXPECT_EQ(client.send(request, {}).error().code, ErrorCode::Unavailable);
    request.url = QUrl(QStringLiteral("http://%1.onion/").arg(QString(56, u'a')));
    EXPECT_EQ(client.send(request, {}).error().code, ErrorCode::InvalidArgument);
}

TEST(CurlHttpClientTest, WithoutTorNothingIsSent)
{
    HttpRequest request;
    request.url = QUrl(QStringLiteral("https://example.org/"));
    request.viaTor = true;
    EXPECT_EQ(CurlHttpClient().send(request, {}).error().code, ErrorCode::Unavailable);
}

TEST(CurlHttpClientTest, AReceiverGetsTheBodyOfASuccessOnly)
{
    const LocalServer server([](const QByteArray& request) {
        return request.startsWith("GET /missing") ? LocalServer::reply("no", {}, "404 Not Found") : LocalServer::reply(QByteArray(300000, 'x'), "ETag: \"a\"\r\n");
    });
    CurlHttpClient client([] {
        NetworkOptions options;
        options.maxBytes = 1000; // Does not concern the files.
        return options;
    });
    qsizetype received = 0;
    QByteArray tag;
    auto request = localRequest(server.url());
    request.receiver = [&](const HttpResponse& head, const char*, qsizetype size) {
        EXPECT_EQ(head.status, 200);
        tag = head.headers.value("etag");
        received += size;
        return true;
    };
    const auto response = client.send(request, {});
    ASSERT_TRUE(response) << errorOf(response);
    EXPECT_EQ(received, 300000);
    EXPECT_EQ(tag, "\"a\"");
    EXPECT_TRUE(response->body.isEmpty());
    received = 0;
    request.url = server.url(QStringLiteral("/missing"));
    EXPECT_EQ(client.send(request, {})->status, 404);
    EXPECT_EQ(received, 0);
    request.url = server.url();
    request.receiver = [](const HttpResponse&, const char*, qsizetype) { return false; };
    EXPECT_EQ(client.send(request, {}).error().code, ErrorCode::Cancelled);
}

TEST(CurlHttpClientTest, TheSocksProxyReceivesTheNameWhateverTheEnvironmentSays)
{
    // Answers "no acceptable method" after the greeting; the request must arrive here, and
    // not be sent directly because of no_proxy.
    std::atomic<int> connections{0};
    const int listener = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof address;
    ASSERT_EQ(::bind(listener, reinterpret_cast<sockaddr*>(&address), length), 0);
    ASSERT_EQ(::listen(listener, 1), 0);
    ::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length);
    std::jthread proxy([&] {
        const int client = ::accept(listener, nullptr, nullptr);
        ++connections;
        char greeting[16];
        static_cast<void>(::recv(client, greeting, sizeof greeting, 0));
        ::close(client);
    });
    qputenv("no_proxy", "*");
    CurlHttpClient client([] { return NetworkOptions{}; }, [&address](const std::stop_token&) -> Result<quint16> { return ntohs(address.sin_port); });
    HttpRequest request;
    request.url = QUrl(QStringLiteral("http://%1/").arg(QLatin1String(kOnion)));
    request.viaTor = true;
    request.timeout = 3s;
    EXPECT_FALSE(client.send(request, {}));
    EXPECT_EQ(connections, 1);
    qunsetenv("no_proxy");
    ::shutdown(listener, SHUT_RDWR); // Unblocks accept() when nothing came.
    ::close(listener);
}

// ---- CachingHttpClient --------------------------------------------------------------------------------------

class CacheTest : public Test
{
protected:
    void SetUp() override
    {
        ON_CALL(next, send).WillByDefault([this](const HttpRequest& sent, std::stop_token) -> Result<HttpResponse> {
            return HttpResponse{status, sent.url, {}, "x"};
        });
        request.url = QUrl(QStringLiteral("https://a.org/catalog"));
        request.cacheFor = 60s;
    }
    NiceMock<MockHttpClient> next;
    NetworkOptions options;
    CachingHttpClient cache{next, [this] { return options; }};
    HttpRequest request;
    int status{200};
};

TEST_F(CacheTest, RemembersAnAnswer)
{
    EXPECT_CALL(next, send).Times(1);
    EXPECT_TRUE(cache.send(request, {}));
    EXPECT_EQ(cache.send(request, {})->body, "x");
}
TEST_F(CacheTest, ForgetsOnDemand)
{
    EXPECT_CALL(next, send).Times(2);
    EXPECT_TRUE(cache.send(request, {}));
    cache.clear();
    EXPECT_TRUE(cache.send(request, {}));
}
TEST_F(CacheTest, IgnoresErrorsAccountsAndFormsAndHonorsTheSetting)
{
    EXPECT_CALL(next, send).Times(8);
    const auto twice = [this] { return cache.send(request, {}) && cache.send(request, {}); };
    status = 500;
    EXPECT_TRUE(twice());
    status = 200;
    request.user = QStringLiteral("bob");
    EXPECT_TRUE(twice());
    request.user.clear();
    request.method = "POST";
    EXPECT_TRUE(twice());
    request.method = "GET";
    options.cache = false;
    EXPECT_TRUE(twice());
}
TEST_F(CacheTest, TorAnswersAreSeparate)
{
    EXPECT_CALL(next, send).Times(2);
    EXPECT_TRUE(cache.send(request, {}));
    request.viaTor = true;
    EXPECT_TRUE(cache.send(request, {}));
}
TEST_F(CacheTest, ClosingCancelsTheRequestsWithoutToken)
{
    EXPECT_CALL(next, send).WillOnce([](const HttpRequest&, const std::stop_token& stop) -> Result<HttpResponse> {
        return stop.stop_requested() ? fail(ErrorCode::Cancelled, {}) : Result<HttpResponse>(HttpResponse{});
    });
    cache.close();
    EXPECT_EQ(cache.send(request, {}).error().code, ErrorCode::Cancelled);
}

// ---- DomainInspector ----------------------------------------------------------------------------------------

namespace {

constexpr char kBootstrap[] = R"({"services": [[["com", "net"], ["http://old/", "https://rdap.verisign.com/com/v1/"]],
                                               [["org"], ["https://rdap.publicinterestregistry.org/rdap"]]]})";
constexpr char kRdap[] = R"({"ldhName": "EXAMPLE.ORG", "status": ["active"],
    "nameservers": [{"ldhName": "NS1.EXAMPLE.ORG."}],
    "events": [{"eventAction": "registration", "eventDate": "1995-08-31T04:00:00Z"},
               {"eventAction": "expiration", "eventDate": "2027-08-30T04:00:00Z"}],
    "entities": [{"roles": ["abuse"]}, {"roles": ["registrar"],
                  "vcardArray": ["vcard", [["version", {}, "text", "4.0"], ["fn", {}, "text", "Registrar Ltd"]]]}]})";

} // namespace

TEST(DomainInspectorTest, FindsTheRegistry)
{
    EXPECT_EQ(DomainInspector::rdapServer(kBootstrap, QStringLiteral("NET")), QStringLiteral("https://rdap.verisign.com/com/v1/"));
    EXPECT_EQ(DomainInspector::rdapServer(kBootstrap, QStringLiteral("zz")), QString());
    EXPECT_EQ(DomainInspector::rdapServer("garbage", QStringLiteral("com")), QString());
}

TEST(DomainInspectorTest, ReadsTheRegistryAndDetectsAMove)
{
    StubHttpClient http;
    http.answer("https://data.iana.org/rdap/dns.json", kBootstrap);
    http.answer("https://rdap.publicinterestregistry.org/rdap/domain/example.org", kRdap);
    http.state->answers[QStringLiteral("https://www.example.org/")] = {200, QUrl(QStringLiteral("https://example.net/home")), {}, {}};
    const auto report = DomainInspector(http, false).inspect(QUrl(QStringLiteral("https://www.example.org/search?q=x")));
    ASSERT_TRUE(report) << errorOf(report);
    EXPECT_EQ(report->domain, QStringLiteral("example.org"));
    EXPECT_EQ(report->registrar, QStringLiteral("Registrar Ltd"));
    EXPECT_EQ(report->nameServers, QStringList(QStringLiteral("ns1.example.org")));
    EXPECT_EQ(report->registered.date(), QDate(1995, 8, 31));
    EXPECT_EQ(report->expires.date(), QDate(2027, 8, 30));
    EXPECT_EQ(report->registryError, QString());
    EXPECT_EQ(report->movedTo.host(), QStringLiteral("example.net"));
    EXPECT_TRUE(report->addresses.isEmpty()); // The DNS was not wanted.
}

TEST(DomainInspectorTest, ASubdomainIsNotAMoveAndASilentSiteIsReported)
{
    StubHttpClient http;
    http.answer("https://data.iana.org/rdap/dns.json", kBootstrap);
    http.answer("https://rdap.publicinterestregistry.org/rdap/domain/example.org", kRdap);
    http.state->answers[QStringLiteral("https://example.org/")] = {301, QUrl(QStringLiteral("https://www.example.org/")), {}, {}};
    EXPECT_TRUE(DomainInspector(http, false).inspect(QUrl(QStringLiteral("https://example.org")))->movedTo.isEmpty());
    http.state->answers.remove(QStringLiteral("https://example.org/"));
    const auto silent = DomainInspector(http, false).inspect(QUrl(QStringLiteral("https://example.org")));
    EXPECT_EQ(silent->httpStatus, 0);
    EXPECT_FALSE(silent->siteError.isEmpty());
    EXPECT_FALSE(DomainInspector(http, false).inspect(QUrl(QStringLiteral("https://localhost"))));
}

TEST(DomainInspectorTest, AnOnionAddressIsNeverGivenToARegistry)
{
    StubHttpClient http;
    const auto report = DomainInspector(http).inspect(QUrl(QStringLiteral("http://%1/").arg(QLatin1String(kOnion))));
    ASSERT_TRUE(report);
    ASSERT_EQ(http.state->requests.size(), 1);
    EXPECT_TRUE(http.state->requests[0].viaTor);
    EXPECT_TRUE(report->addresses.isEmpty());
}
