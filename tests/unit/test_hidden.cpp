/// I2P, Hyphanet, Gemini and Gopher, native options of the engines, and bandwidth.
#include "core/AddressPolicy.h"
#include "core/Bandwidth.h"
#include "core/Capsule.h"
#include "core/EngineOptions.h"
#include "core/Hyphanet.h"
#include "TestSupport.h"

using namespace ::testing;
using namespace mse;
using namespace mse::testing_support;
using namespace std::chrono_literals;

namespace {

SearchContext contextOf(Source source, const char* words)
{
    SearchQuery query;
    query.text = QString::fromUtf8(words);
    return {std::move(source), query, {}, {}};
}

HttpResponse page(const char* url, const char* type, const QByteArray& body)
{
    HttpResponse response;
    response.status = 200;
    response.url = QUrl(QString::fromUtf8(url));
    response.headers["content-type"] = type;
    response.body = body;
    return response;
}

constexpr char kKey[] = "USK@5ijbfKSJ4kPZTRDzq363CHteEUiSZjrO-E36vbHvnIU,ZEZqPXeuYiyokY2r0wkhJr5cy7KBH9omkuWDqSC6PLs,AQACAAE/index/5/";
constexpr char kOther[] = "USK@6ijbfKSJ4kPZTRDzq363CHteEUiSZjrO-E36vbHvnIU,ZEZqPXeuYiyokY2r0wkhJr5cy7KBH9omkuWDqSC6PLs,AQACAAE/";

} // namespace

// ---- Names of the hidden networks ---------------------------------------------------------------------------

struct HostCase
{
    const char* name;
    const char* host;
    bool i2p;
    bool hidden;
};
class HiddenHost : public TestWithParam<HostCase>
{
};
TEST_P(HiddenHost, IsRecognized)
{
    const QString host = QString::fromUtf8(GetParam().host);
    EXPECT_EQ(isI2pHost(host), GetParam().i2p);
    EXPECT_EQ(isHiddenHost(host), GetParam().hidden);
}
INSTANTIATE_TEST_SUITE_P(Hosts, HiddenHost,
                         Values(HostCase{"Name", "stats.i2p", true, true}, HostCase{"Upper", "STATS.I2P", true, true}, HostCase{"Onion", kOnion, false, true},
                                HostCase{"Web", "i2p.net", false, false}, HostCase{"Suffix", "ai2p", false, false}, HostCase{"Trap", "stats.i2p.org", false, false},
                                HostCase{"Empty", "", false, false}),
                         caseName<HostCase>);

TEST(HiddenNames, AKeyOfHyphanetHasThreeParts)
{
    EXPECT_TRUE(isHyphanetKey(QLatin1String(kKey)));
    EXPECT_FALSE(isHyphanetKey(QStringLiteral("https://example.org/USK@a")));
    EXPECT_FALSE(isHyphanetKey(QStringLiteral("USK@../../config/")));
    EXPECT_FALSE(isHyphanetKey(QString()));
}

// ---- I2P ----------------------------------------------------------------------------------------------------

class I2pTest : public DirectoryTest
{
protected:
    void SetUp() override
    {
        auto backend = std::make_unique<FakeI2p>();
        router = backend->shared;
        service = std::make_unique<I2pService>(std::move(backend), at(QStringLiteral("i2p")), [] { return QStringList{QStringLiteral("notransit=true")}; });
        service->setPatience(300ms);
    }
    std::shared_ptr<FakeI2p::Shared> router;
    std::unique_ptr<I2pService> service;
};

TEST_F(I2pTest, GivesTheProxyWhenItIsReady)
{
    router->state.ready = true;
    const auto port = service->port();
    ASSERT_TRUE(port) << errorOf(port);
    EXPECT_EQ(*port, router->port);
    EXPECT_NE(*port, 0);
    EXPECT_EQ(router->options, QStringList{QStringLiteral("notransit=true")});
    EXPECT_EQ(service->port().value_or(0), *port); // One router for the whole process.
}

TEST_F(I2pTest, ReportsASlowConnectionAndACancellation)
{
    router->state.routers = 12;
    const auto late = service->port();
    ASSERT_FALSE(late);
    EXPECT_EQ(late.error().code, ErrorCode::Timeout);
    EXPECT_TRUE(late.error().message.contains(QStringLiteral("12")));
    std::stop_source stop;
    stop.request_stop();
    EXPECT_EQ(service->port(stop.get_token()).error().code, ErrorCode::Cancelled);
}

TEST_F(I2pTest, TwoProgramsCannotShareTheSameRouter)
{
    router->state.ready = true;
    ASSERT_TRUE(service->port());
    I2pService second(std::make_unique<FakeI2p>(), at(QStringLiteral("i2p")));
    EXPECT_EQ(second.start().error().code, ErrorCode::Unavailable);
}

TEST_F(I2pTest, ClosesOnceAndDoesNotStartAgain)
{
    router->state.ready = true;
    ASSERT_TRUE(service->port());
    service->close();
    service->close();
    EXPECT_EQ(router->stops, 1);
    EXPECT_EQ(service->port().error().code, ErrorCode::Cancelled);
}

TEST_F(I2pTest, LeavesTheNetworkWhenItIsPaused)
{
    router->state.ready = true;
    ASSERT_TRUE(service->port());
    service->pause();
    QElapsedTimer timer;
    timer.start();
    while (router->stops == 0 && timer.elapsed() < 20000) {
        QThread::msleep(5);
    }
    EXPECT_EQ(router->stops, 1);
    service->pause(); // Nothing more to stop.
    // i2pd cannot start twice in a process, so the user must know what to do.
    const auto again = service->port();
    ASSERT_FALSE(again);
    EXPECT_TRUE(again.error().message.contains(QStringLiteral("Restart the program")));
    EXPECT_EQ(router->stops, 1);
    I2pService other(std::make_unique<FakeI2p>(), at(QStringLiteral("i2p")));
    EXPECT_TRUE(other.start()); // The folder is free for another process.
}

TEST_F(I2pTest, WithoutTheEngineTheErrorIsClear)
{
    I2pService none(nullptr, at(QStringLiteral("none")));
    EXPECT_EQ(none.port().error().code, ErrorCode::Unavailable);
    EXPECT_FALSE(none.state().running);
}

TEST(I2pHttp, TheNameOnlyGoesToTheLocalProxyWhichIsAskedAgain)
{
    int count = 0;
    QByteArray received;
    LocalServer proxy([&](const QByteArray& request) {
        received = request;
        return ++count == 1 ? LocalServer::reply("<title>I2Pd HTTP proxy</title>", {}, "500 Error") : LocalServer::reply("found");
    });
    CurlHttpClient client([] { return NetworkOptions{}; }, {}, [&](const std::stop_token&) { return Result<quint16>(quint16(proxy.port())); });
    HttpRequest request;
    request.url = QUrl(QStringLiteral("http://site.i2p/search?q=a"));
    request.timeout = 5s;
    const auto response = client.send(request, {});
    ASSERT_TRUE(response) << errorOf(response);
    EXPECT_EQ(response->body, "found");
    EXPECT_EQ(count, 2);
    EXPECT_TRUE(received.startsWith("GET http://site.i2p/search?q=a HTTP/1.1")) << received.toStdString();
}

TEST(I2pHttp, ASiteCannotSendTheReaderToTheWeb)
{
    LocalServer proxy([](const QByteArray&) { return LocalServer::reply({}, "Location: https://example.org/\r\n", "302 Found"); });
    CurlHttpClient client([] { return NetworkOptions{}; }, {}, [&](const std::stop_token&) { return Result<quint16>(quint16(proxy.port())); });
    HttpRequest request;
    request.url = QUrl(QStringLiteral("http://site.i2p/"));
    request.timeout = 5s;
    EXPECT_EQ(client.send(request, {}).error().code, ErrorCode::Blocked);
    EXPECT_EQ(proxy.requests(), 1);
}

TEST(I2pHttp, WithoutARouterNothingIsSent)
{
    CurlHttpClient client;
    HttpRequest request;
    request.url = QUrl(QStringLiteral("http://site.i2p/"));
    EXPECT_EQ(client.send(request, {}).error().code, ErrorCode::Unavailable);
}

// ---- Hyphanet -----------------------------------------------------------------------------------------------

class HyphanetTest : public Test
{
protected:
    StubHttpClient http;
    HyphanetOptions options{true, QUrl(QStringLiteral("http://127.0.0.1:8888/")), 5s, 4};
    HyphanetClient client{http, [this] { return options; }};
};

TEST_F(HyphanetTest, FindsTheFreesitesThatContainEveryWord)
{
    const QByteArray other(kOther);
    http.answer("http://127.0.0.1:8888/USK@", "<a href=\"/" + other + "garden/3/\">Garden</a> Roses and <b>vegetables</b><a href=\"/" + other +
                                                  "garden/4/\">Garden, new</a> roses<a href=\"/" + other + "cars/1/\">Cars</a> No plant"
                                                  "<a href=\"http://evil.org/roses\">roses garden</a><a href=\"/config/roses-garden\">x</a>");
    HyphanetProvider provider(client);
    const auto results = provider.search(contextOf(makeSource("h", SourceKind::Hyphanet, kKey), "ROSES garden"));
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 1);
    EXPECT_EQ(results->first().title, QStringLiteral("Garden"));
    EXPECT_EQ(results->first().url.host(), QStringLiteral("127.0.0.1"));
    EXPECT_TRUE(results->first().summary.contains(QStringLiteral("vegetables")));
    EXPECT_TRUE(http.state->requests.first().url.query().contains(QStringLiteral("max-size=4194304")));
}

TEST_F(HyphanetTest, RecognizesTheNode)
{
    http.answer("http://127.0.0.1:8888/", "<title>Browse Freenet (my node)</title>");
    EXPECT_EQ(client.version().value_or(QString()), QStringLiteral("Browse Freenet (my node)"));
    http.answer("http://127.0.0.1:8888/", "<title>Router</title>");
    EXPECT_EQ(client.version().error().code, ErrorCode::Format);
}

TEST_F(HyphanetTest, RefusesWhatIsNotSafe)
{
    EXPECT_EQ(client.version().error().code, ErrorCode::Unavailable); // The node does not run.
    EXPECT_EQ(client.fetch(QStringLiteral("config/")).error().code, ErrorCode::InvalidArgument);
    options.node = QUrl(QStringLiteral("http://node.example.org:8888/"));
    EXPECT_EQ(client.version().error().code, ErrorCode::Blocked);
    options.node = QUrl(QStringLiteral("file:///etc/passwd"));
    EXPECT_EQ(client.version().error().code, ErrorCode::InvalidArgument);
    options.enabled = false;
    EXPECT_EQ(client.version().error().code, ErrorCode::Unavailable);
}

// ---- Gemini and Gopher --------------------------------------------------------------------------------------

class CapsuleTest : public DirectoryTest
{
protected:
    CapsuleClient open()
    {
        return {[this](const CapsuleExchange& order, const std::stop_token&) -> Result<CapsuleReply> {
                    orders.append(order);
                    return replies.isEmpty() ? Result<CapsuleReply>(fail(ErrorCode::Network, QStringLiteral("no answer"))) : replies.takeFirst();
                },
                at(QStringLiteral("pins.json"))};
    }
    static CapsuleReply reply(const QByteArray& data, const QByteArray& certificate = "aa", int days = 10)
    {
        return {data, certificate, QDateTime::currentDateTimeUtc().addDays(days)};
    }
    QList<CapsuleExchange> orders;
    QList<CapsuleReply> replies;
};

TEST_F(CapsuleTest, SearchesGemini)
{
    replies = {reply("20 text/gemini; charset=utf-8\r\n# Results\n=> gemini://a.org/x 1. First page\n> Text of the page\n> and more\n=> /next Next page\n=> https://web.org/ Web\n")};
    auto client = open();
    CapsuleProvider provider(client);
    const auto results = provider.search(contextOf(makeSource("g", SourceKind::Capsule, "gemini://search.org/s?{query}"), "a b&c"));
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 2);
    EXPECT_EQ(results->first().title, QStringLiteral("First page"));
    EXPECT_EQ(results->first().summary, QStringLiteral("Text of the page and more"));
    EXPECT_EQ(orders.first().request, "gemini://search.org/s?a%20b%26c\r\n");
}

TEST_F(CapsuleTest, SearchesGopher)
{
    replies = {{"iNot a link\tfake\t(NULL)\t0\r\n0Notes\t/notes.txt\tb.org\t70\r\n1Menu\t/m\tc.org\t7070\r\nhWeb\tURL:https://d.org/\tb.org\t70\r\n3Error\t\t\t0\r\n.\r\n", {}, {}}};
    auto client = open();
    CapsuleProvider provider(client);
    const auto results = provider.search(contextOf(makeSource("v", SourceKind::Capsule, "gopher://search.org/7/v2?{query}"), "two words"));
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 3);
    EXPECT_EQ(results->at(0).url, QUrl(QStringLiteral("gopher://b.org/0/notes.txt")));
    EXPECT_EQ(results->at(1).url, QUrl(QStringLiteral("gopher://c.org:7070/1/m")));
    EXPECT_EQ(results->at(2).url, QUrl(QStringLiteral("https://d.org/")));
    EXPECT_EQ(orders.first().request, "/v2\ttwo words\r\n");
}

TEST_F(CapsuleTest, RemembersTheCertificate)
{
    replies = {reply("20 \r\nok"), reply("20 \r\nok"), reply("20 \r\nok", "bb"), reply("20 \r\nok", "")};
    const QUrl url(QStringLiteral("gemini://a.org"));
    ASSERT_TRUE(open().fetch(url));
    ASSERT_TRUE(open().fetch(url)); // The file is read again.
    EXPECT_EQ(open().fetch(url).error().code, ErrorCode::Certificate);
    EXPECT_EQ(open().fetch(QUrl(QStringLiteral("gemini://b.org"))).error().code, ErrorCode::Certificate);
}

TEST_F(CapsuleTest, AnExpiredCertificateCanBeReplaced)
{
    replies = {reply("20 \r\nok", "aa", -1), reply("20 \r\nok", "bb")};
    const QUrl url(QStringLiteral("gemini://a.org"));
    ASSERT_TRUE(open().fetch(url));
    EXPECT_TRUE(open().fetch(url));
}

TEST_F(CapsuleTest, FollowsRedirectionsInsideTheNetworkOnly)
{
    auto client = open();
    replies = {reply("30 /new\r\n"), reply("20 text/plain\r\nhello")};
    const auto moved = client.fetch(QUrl(QStringLiteral("gemini://a.org/old")));
    ASSERT_TRUE(moved) << errorOf(moved);
    EXPECT_EQ(moved->url.path(), QStringLiteral("/new"));
    EXPECT_EQ(moved->body, "hello");
    replies = {reply("31 https://web.org/\r\n")};
    EXPECT_EQ(client.fetch(QUrl(QStringLiteral("gemini://a.org/"))).error().code, ErrorCode::InvalidArgument);
    replies = QList<CapsuleReply>(20, reply("30 /loop\r\n"));
    EXPECT_FALSE(client.fetch(QUrl(QStringLiteral("gemini://a.org/loop"))));
    EXPECT_GT(replies.size(), 10);
}

struct GeminiAnswer
{
    const char* name;
    const char* data;
};
class GeminiRefusal : public CapsuleTest, public WithParamInterface<GeminiAnswer>
{
};
TEST_P(GeminiRefusal, IsAnError)
{
    replies = {reply(GetParam().data)};
    EXPECT_FALSE(open().fetch(QUrl(QStringLiteral("gemini://a.org/"))));
}
INSTANTIATE_TEST_SUITE_P(Answers, GeminiRefusal,
                         Values(GeminiAnswer{"Input", "10 Your words\r\n"}, GeminiAnswer{"NotFound", "51 Not found\r\n"}, GeminiAnswer{"Certificate", "60 Who are you\r\n"},
                                GeminiAnswer{"Empty", ""}, GeminiAnswer{"Garbage", "hello\r\nworld"}, GeminiAnswer{"NoLine", "20 text/gemini"}),
                         caseName<GeminiAnswer>);

TEST(CapsulePage, ThePageCannotInjectHtml)
{
    const QByteArray attack = "# <script>a</script>\n<img src=x>\n=> javascript:alert(1) <b>\"\n=> /a\"onclick=\"b x\n```\n<i>\n```\n* <u>\n> <s>\n##\n";
    const QString html = capsuleHtml(page("gemini://a.org/", "text/gemini", attack));
    for (const char* tag : {"<script", "<img", "<b>", "<i>", "<u>", "<s>", "\"onclick"}) {
        EXPECT_FALSE(html.contains(QLatin1String(tag))) << tag << '\n' << html.toStdString();
    }
    EXPECT_TRUE(html.contains(QStringLiteral("<h1>&lt;script&gt;")));
    const QString menu = capsuleHtml(page("gopher://a.org/1", "text/gopher-menu", "i<script>\tx\tx\t0\r\n1<b>\t/\"x\ta.org\t70\r\n"));
    EXPECT_FALSE(menu.contains(QStringLiteral("<script>")));
    EXPECT_FALSE(menu.contains(QStringLiteral("<b>")));
}

TEST(CapsuleTransport, GopherIsRefusedWhenOnlyEncryptionIsAccepted)
{
    NetworkOptions options;
    options.httpsOnly = true;
    const auto transport = createCapsuleTransport([options] { return options; }, {}, nullptr);
    EXPECT_EQ(transport({QUrl(QStringLiteral("gopher://a.org/")), "\r\n"}, {}).error().code, ErrorCode::Blocked);
}

TEST(CapsuleTransport, APrivateAddressIsRefused)
{
    LocalServer server([](const QByteArray&) { return QByteArray("secret"); });
    const auto transport = createCapsuleTransport([] { return NetworkOptions{}; }, {}, nullptr);
    EXPECT_FALSE(transport({QUrl(QStringLiteral("gopher://127.0.0.1:%1/").arg(server.port())), "\r\n", 2s}, {}));
    EXPECT_EQ(server.requests(), 0);
}

// ---- Native options -----------------------------------------------------------------------------------------

struct OptionCase
{
    const char* name;
    SettingSection engine;
    const char* line;
    bool accepted;
};
class NativeOption : public TestWithParam<OptionCase>
{
};
TEST_P(NativeOption, IsFiltered)
{
    QStringList refused;
    const auto options = extraOptions(GetParam().engine, {QString::fromUtf8(GetParam().line)}, &refused);
    EXPECT_EQ(options.size() == 1, GetParam().accepted);
    EXPECT_EQ(refused.isEmpty(), GetParam().accepted);
}
INSTANTIATE_TEST_SUITE_P(Lines, NativeOption,
                         Values(OptionCase{"TorAccepted", SettingSection::Tor, "NumEntryGuards 4", true}, OptionCase{"TorControl", SettingSection::Tor, "ControlPort 9051", false},
                                OptionCase{"TorSocks", SettingSection::Tor, "socksport 0.0.0.0:9050", false}, OptionCase{"TorRelay", SettingSection::Tor, "ORPort 9001", false},
                                OptionCase{"I2pAccepted", SettingSection::I2p, "limits.transittunnels=100", true}, OptionCase{"I2pFolder", SettingSection::I2p, "datadir=/etc", false},
                                OptionCase{"I2pConsole", SettingSection::I2p, "http.address=0.0.0.0", false}, OptionCase{"Torrent", SettingSection::Torrent, "cache_size=100", true},
                                OptionCase{"TorrentAgent", SettingSection::Torrent, "user_agent=x", false}, OptionCase{"Ed2k", SettingSection::Ed2k, "SlowSourceTimeout=9", true},
                                OptionCase{"Ed2kFolder", SettingSection::Ed2k, "IncomingDir=/", false}, OptionCase{"NoValue", SettingSection::Torrent, "nothing", false},
                                OptionCase{"NewLine", SettingSection::Tor, "Nickname a\nControlPort 1", false}),
                         caseName<OptionCase>);

struct ScheduleCase
{
    const char* name;
    const char* mode;
    const char* days;
    int from;
    int to;
    const char* date;
    bool reduced;
};
class ReducedSpeed : public TestWithParam<ScheduleCase>
{
};
TEST_P(ReducedSpeed, FollowsTheSchedule)
{
    const auto& c = GetParam();
    Settings settings;
    settings.reducedSpeed = QString::fromUtf8(c.mode);
    settings.reducedDays = QString::fromUtf8(c.days);
    settings.reducedFrom = c.from;
    settings.reducedTo = c.to;
    settings.torrentMaxDownload = 900;
    settings.reducedDownload = 10;
    const auto now = QDateTime::fromString(QString::fromUtf8(c.date), Qt::ISODate);
    EXPECT_EQ(isReduced(settings, now), c.reduced);
    EXPECT_EQ(torrentOptions(settings, now).maxDownload, c.reduced ? 10 : 900);
}
INSTANTIATE_TEST_SUITE_P(Times, ReducedSpeed,
                         Values(ScheduleCase{"Never", "never", "all", 0, 24, "2026-12-28T12:00:00", false}, ScheduleCase{"Always", "always", "all", 0, 0, "2026-12-28T12:00:00", true},
                                ScheduleCase{"Inside", "schedule", "all", 8, 18, "2026-12-28T08:00:00", true}, ScheduleCase{"End", "schedule", "all", 8, 18, "2026-12-28T18:00:00", false},
                                ScheduleCase{"NightBefore", "schedule", "all", 22, 6, "2026-12-28T23:00:00", true}, ScheduleCase{"NightAfter", "schedule", "all", 22, 6, "2026-12-28T05:59:00", true},
                                ScheduleCase{"NightOutside", "schedule", "all", 22, 6, "2026-12-28T12:00:00", false},
                                ScheduleCase{"Weekend", "schedule", "weekdays", 8, 18, "2026-12-27T12:00:00", false},
                                ScheduleCase{"OnlyWeekend", "schedule", "weekend", 8, 18, "2026-12-28T12:00:00", false}),
                         caseName<ScheduleCase>);

TEST(EngineOptionsTest, WritesTheConfigurationOfTor)
{
    Settings settings;
    settings.torExit = QStringLiteral("fr, DE");
    settings.torMaxSpeed = 10;
    settings.torExtra = {QStringLiteral("NumEntryGuards 4"), QStringLiteral("DataDirectory /etc")};
    auto lines = torOptions(settings);
    EXPECT_THAT(lines, Contains(QStringLiteral("ExitNodes {fr},{de}")));
    EXPECT_THAT(lines, Contains(QStringLiteral("BandwidthRate 75 KBytes"))); // The minimum of Tor.
    EXPECT_THAT(lines, Contains(QStringLiteral("NumEntryGuards 4")));
    EXPECT_FALSE(lines.join(u'\n').contains(QStringLiteral("DataDirectory")));
    settings.torBridges = {QStringLiteral("Bridge obfs4 1.2.3.4:443 AAAA cert=x"), QStringLiteral("bad\nControlPort 1")};
    settings.torEntry = QStringLiteral("fr");
    lines = torOptions(settings);
    EXPECT_THAT(lines, Contains(QStringLiteral("UseBridges 1")));
    EXPECT_THAT(lines, Contains(QStringLiteral("Bridge obfs4 1.2.3.4:443 AAAA cert=x")));
    EXPECT_FALSE(lines.join(u'\n').contains(QStringLiteral("ControlPort")));
    EXPECT_FALSE(lines.join(u'\n').contains(QStringLiteral("EntryNodes"))); // Tor refuses both.
}

TEST(EngineOptionsTest, AnOptionOfI2pIsGivenOnce)
{
    Settings settings;
    settings.i2pTransit = false;
    settings.i2pExtra = {QStringLiteral("bandwidth=X"), QStringLiteral("limits.coresize=0")};
    const auto lines = i2pOptions(settings);
    EXPECT_THAT(lines, Contains(QStringLiteral("notransit=true")));
    EXPECT_EQ(std::ranges::count_if(lines, [](const QString& line) { return line.startsWith(QStringLiteral("bandwidth=")); }), 1);
    EXPECT_THAT(lines, Contains(QStringLiteral("bandwidth=X")));
}

TEST(EngineOptionsTest, TheProxyIsOnlyGivenToTheChosenEngines)
{
    const auto has = [](const NativeOptions& options, const char* name) {
        return std::ranges::any_of(options, [name](const auto& option) { return option.first == QLatin1String(name); });
    };
    const auto now = QDateTime::currentDateTime();
    Settings settings;
    settings.proxy = QStringLiteral("socks5h://bob:secret@proxy.org:1080");
    EXPECT_FALSE(has(torrentOptions(settings, now).native, "proxy_hostname"));
    settings.torrentProxy = settings.ed2kProxy = true;
    EXPECT_TRUE(has(torrentOptions(settings, now).native, "proxy_hostname"));
    EXPECT_TRUE(has(ed2kOptions(settings, now).native, "Proxy/ProxyName"));
    EXPECT_FALSE(torOptions(settings).join(u'\n').contains(QStringLiteral("proxy.org")));
}

TEST(EngineOptionsTest, NoPeerToPeerWhenEverythingGoesThroughTor)
{
    Settings settings;
    settings.torForEverything = true;
    EXPECT_FALSE(torrentOptions(settings, QDateTime::currentDateTime()).allowed);
    EXPECT_FALSE(ed2kOptions(settings, QDateTime::currentDateTime()).allowed);
}

TEST(AddressFilterTest, ReadsBothFormats)
{
    const auto ranges = readAddressFilter("# list\n001.002.003.000 - 001.002.003.255 , 100 , Bad\r\n5.6.7.0 - 5.6.7.9 , 200 , Accepted\n"
                                          "Company: with colon:8.8.0.0-8.8.0.255\nnonsense\n9.9.9.9 - x\n");
    ASSERT_EQ(ranges.size(), 2);
    EXPECT_EQ(ranges[0].first, QStringLiteral("1.2.3.0"));
    EXPECT_EQ(ranges[0].last, QStringLiteral("1.2.3.255"));
    EXPECT_EQ(ranges[1].first, QStringLiteral("8.8.0.0"));
}

// ---- Bandwidth ----------------------------------------------------------------------------------------------

TEST(SmootherTest, DisabledItSetsNoLimit)
{
    Smoother smoother;
    EXPECT_EQ(smoother.limits({1000000, 5000, 0}, {false, 100, 5}), (Smoother::Speeds{0, 0, 0}));
    EXPECT_EQ(smoother.target(), 0);
}

TEST(SmootherTest, SharesTheWholeTargetAndNeverMore)
{
    Smoother smoother;
    for (const Smoother::Speeds& measured : {Smoother::Speeds{0, 0, 0}, {900000, 900000, 900000}, {0, 5000000, 100}, {1, 2, 3}}) {
        const auto limits = smoother.limits(measured, {true, 600000, 5});
        EXPECT_EQ(limits[0] + limits[1] + limits[2], 600000);
        EXPECT_THAT(limits, Each(Gt(0))); // 0 would mean no limit.
    }
    const auto unequal = smoother.limits({5000000, 0, 10000}, {true, 600000, 5});
    EXPECT_GT(unequal[0], 500000); // What the others do not use.
}

TEST(SmootherTest, FollowsTheAverageWithoutPeaks)
{
    Smoother smoother;
    for (int i = 0; i < 60; ++i) {
        static_cast<void>(smoother.limits({1000000, 0, 0}, {true, 0, 5}));
    }
    const qint64 steady = smoother.target();
    static_cast<void>(smoother.limits({9000000, 0, 0}, {true, 0, 20}));
    EXPECT_LT(smoother.target(), steady * 2); // One peak of nine times the speed.
}

TEST(SmootherTest, TheMostRestrictiveLimitWins)
{
    EXPECT_EQ(strictest(0, 0), 0);
    EXPECT_EQ(strictest(0, 5), 5);
    EXPECT_EQ(strictest(5, 0), 5);
    EXPECT_EQ(strictest(7, 5), 5);
}

TEST(RateGateTest, KeepsASteadySpeedForEveryThread)
{
    RateGate gate;
    gate.setSpeed(1000000);
    QElapsedTimer timer;
    timer.start();
    {
        std::vector<std::jthread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([&gate](const std::stop_token& stop) {
                for (int block = 0; block < 10; ++block) {
                    gate.pass(15000, stop);
                }
            });
        }
        for (auto& thread : threads) {
            thread.join();
        }
    }
    EXPECT_GE(timer.elapsed(), 450); // 600 kB, with a burst of a tenth of a second.
    EXPECT_LT(timer.elapsed(), 1500);
}

TEST(RateGateTest, OpensAndStopsAtOnce)
{
    RateGate gate;
    QElapsedTimer timer;
    timer.start();
    gate.pass(1LL << 40, {});
    gate.setSpeed(10);
    std::stop_source stop;
    stop.request_stop();
    gate.pass(1000000, stop.get_token());
    EXPECT_LT(timer.elapsed(), 200);
}
