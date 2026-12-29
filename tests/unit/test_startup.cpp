/// Verification of the connections and of the addresses, and traffic of each protocol.
#include "core/SystemCheck.h"
#include "TestSupport.h"

#include <QElapsedTimer>
#include <QJsonArray>

using namespace ::testing;
using namespace mse;
using namespace mse::testing_support;
using namespace std::chrono_literals;
using Subject = SystemCheck::Subject;
using State = SystemCheck::State;

namespace {

WatchTarget target(const char* url, bool list = false, bool reviewed = true)
{
    const QUrl address(QString::fromUtf8(url));
    return {address.host(), address.host(), address, list, reviewed};
}

} // namespace

// ---- SourceWatcher ------------------------------------------------------------------------------------------

struct ProbeCase
{
    const char* name;
    int status;
    const char* finalUrl;
    bool reviewed;
    WatchState state;
    WatchConfidence confidence;
};
class WatchProbe : public TestWithParam<ProbeCase>
{
};
TEST_P(WatchProbe, ClassifiesTheAnswer)
{
    const auto& c = GetParam();
    StubHttpClient http;
    HttpResponse answer;
    answer.status = c.status;
    answer.url = QUrl(QString::fromUtf8(c.finalUrl));
    http.state->answers[QStringLiteral("https://site.org/")] = answer;
    const auto record = SourceWatcher::probe(http, target("https://site.org/", false, c.reviewed));
    EXPECT_EQ(record.state, c.state);
    EXPECT_EQ(record.confidence, c.confidence);
    EXPECT_EQ(http.state->requests.first().method, "HEAD");
}
INSTANTIATE_TEST_SUITE_P(Answers, WatchProbe,
                         Values(ProbeCase{"Works", 200, "https://site.org/", true, WatchState::Active, WatchConfidence::High},
                                ProbeCase{"NotReviewed", 200, "https://site.org/", false, WatchState::Active, WatchConfidence::Medium},
                                ProbeCase{"Subdomain", 200, "https://www.site.org/", true, WatchState::Active, WatchConfidence::High},
                                ProbeCase{"Refuses", 403, "https://site.org/", true, WatchState::Active, WatchConfidence::High},
                                ProbeCase{"Moved", 200, "https://other.net/", true, WatchState::Moved, WatchConfidence::Low},
                                ProbeCase{"Broken", 503, "https://site.org/", true, WatchState::Unavailable, WatchConfidence::Low}),
                         caseName<ProbeCase>);

TEST(WatchList, NeedsAcceptableServers)
{
    StubHttpClient http;
    http.answer("https://a.org/server.met", serverMet({{0x5DB8D822, 4242, QStringLiteral("One"), {}}, {0x7F000001, 4242, QStringLiteral("Private"), {}}}));
    http.answer("https://b.org/server.met", "<html>parked domain</html>");
    const auto good = SourceWatcher::probe(http, target("https://a.org/server.met", true));
    EXPECT_EQ(good.state, WatchState::Active);
    EXPECT_EQ(good.servers, 1);
    EXPECT_EQ(SourceWatcher::probe(http, target("https://b.org/server.met", true)).state, WatchState::Unavailable);
    EXPECT_EQ(SourceWatcher::probe(http, target("https://c.org/server.met", true)).state, WatchState::Unavailable);
}

TEST(WatchList, ABadCertificateIsReported)
{
    MockHttpClient http;
    EXPECT_CALL(http, send).WillOnce(Return(fail(ErrorCode::Certificate, QStringLiteral("expired"))));
    const auto record = SourceWatcher::probe(http, target("https://a.org/"));
    EXPECT_EQ(record.state, WatchState::Insecure);
    EXPECT_EQ(record.detail, QStringLiteral("expired"));
}

class WatcherTest : public DirectoryTest
{
protected:
    void check(SourceWatcher& watcher)
    {
        QSignalSpy finished(&watcher, &SourceWatcher::finished);
        watcher.check({target("https://a.org/"), target("https://b.org/")});
        ASSERT_TRUE(finished.wait(4000));
    }
    StubHttpClient http;
};

TEST_F(WatcherTest, RemembersTheHistory)
{
    http.answer("https://a.org/", {});
    {
        SourceWatcher watcher(http, at(QStringLiteral("watch.json")));
        check(watcher);
        EXPECT_EQ(watcher.record(QStringLiteral("a.org")).availability(), 100);
        EXPECT_EQ(watcher.record(QStringLiteral("b.org")).availability(), 0);
    }
    http.answer("https://b.org/", {});
    SourceWatcher watcher(http, at(QStringLiteral("watch.json")));
    EXPECT_TRUE(watcher.lastCheck().isValid());
    check(watcher);
    const auto record = watcher.record(QStringLiteral("b.org"));
    EXPECT_EQ(record.availability(), 50);
    EXPECT_EQ(record.changes.size(), 2);
    EXPECT_EQ(watcher.record(QStringLiteral("a.org")).changes.size(), 1);
}

TEST_F(WatcherTest, WritesTheReports)
{
    http.answer("https://a.org/", {});
    SourceWatcher watcher(http, at(QStringLiteral("watch.json")));
    check(watcher);
    WatchTarget formula = target("https://a.org/");
    formula.name = QStringLiteral("=HYPERLINK(\"x\")");
    const auto csv = watcher.report({formula}, QStringLiteral("csv"));
    EXPECT_FALSE(csv.contains("\n=HYPER")); // A spreadsheet must not run it.
    EXPECT_FALSE(csv.contains("\n\"=HYPER"));
    const auto json = QJsonDocument::fromJson(watcher.report({formula}, QStringLiteral("json"))).array();
    EXPECT_EQ(json[0].toObject()[QStringLiteral("state")].toString(), QStringLiteral("active"));
    EXPECT_TRUE(watcher.report({formula}, QStringLiteral("yaml")).contains("state: \"active\""));
}

// ---- SystemCheck --------------------------------------------------------------------------------------------

class SystemCheckTest : public DirectoryTest
{
protected:
    void SetUp() override
    {
        auto client = std::make_unique<StubHttpClient>();
        http = client->state;
        client->answer("https://", {});
        auto engine = std::make_unique<FakeEd2k>();
        ed2k = engine->state;
        auto router = std::make_unique<FakeI2p>();
        i2p = router->shared;
        i2p->state.ready = true;
        i2p->state.routers = 321;
        auto node = std::make_unique<FakeHyphanet>();
        hyphanet = node->shared;
        services = std::make_unique<Services>(paths(), Services::Dependencies{std::move(client), std::make_unique<MemorySecretStore>(), std::move(engine),
                                                                              std::make_unique<FakeTor>(), nullptr, std::move(router), {}, std::move(node)});
        services->i2p().setPatience(300ms);
        services->hyphanet().setPatience(300ms);
        check = std::make_unique<SystemCheck>(*services);
        check->setPatience(1s);
    }
    void change(const std::function<void(Settings&)>& edit)
    {
        auto settings = services->settings();
        edit(settings);
        ASSERT_TRUE(services->setSettings(settings));
    }
    void run()
    {
        QSignalSpy finished(check.get(), &SystemCheck::finished);
        check->start();
        ASSERT_TRUE(finished.wait(8000));
        EXPECT_FALSE(check->isRunning());
        EXPECT_EQ(check->progress(), 100);
        QTest::qWait(20);
        EXPECT_EQ(finished.count(), 1);
    }
    [[nodiscard]] SystemCheck::Item item(Subject subject, SourceGroup group = SourceGroup::Web) const
    {
        for (const auto& each : check->items()) {
            if (each.subject == subject && (subject != Subject::Sites || each.group == group)) {
                return each;
            }
        }
        ADD_FAILURE() << "No line " << int(subject);
        return {};
    }
    std::shared_ptr<StubHttpClient::State> http;
    std::shared_ptr<FakeEd2k::State> ed2k;
    std::shared_ptr<FakeI2p::Shared> i2p;
    std::shared_ptr<FakeHyphanet::Shared> hyphanet;
    std::unique_ptr<Services> services;
    std::unique_ptr<SystemCheck> check;
};

TEST_F(SystemCheckTest, ContactsNoNetworkThatIsNotEnabled)
{
    change([](Settings& s) { s.torEnabled = s.i2pEnabled = s.ed2kEnabled = s.hyphanetEnabled = false; });
    run();
    for (const auto subject : {Subject::Ed2k, Subject::Kad, Subject::Tor, Subject::I2p, Subject::Hyphanet}) {
        EXPECT_EQ(item(subject).state, State::Skipped) << int(subject);
    }
    EXPECT_EQ(i2p->port, 0);
    EXPECT_FALSE(ed2k->status.running);
    EXPECT_EQ(item(Subject::Files).state, State::Ok);
    EXPECT_EQ(item(Subject::Sites, SourceGroup::Web).state, State::Ok);
}

TEST_F(SystemCheckTest, GroupsTheAnswersOfTheSites)
{
    // Each change draws the window again: one for each site blocked the interface for minutes.
    change([](Settings& s) { s.torEnabled = s.i2pEnabled = s.ed2kEnabled = s.hyphanetEnabled = false; });
    QStringList web;
    for (const auto& source : services->sources().sources()) {
        if (source.group == SourceGroup::Web) {
            web.append(source.id);
        }
    }
    ASSERT_TRUE(services->sources().setEnabled(web, true));
    {
        const QMutexLocker lock(&http->mutex);
        http->answers[QStringLiteral("http://")].status = 200;
    }
    QSignalSpy answers(&services->watcher(), &SourceWatcher::changed);
    QSignalSpy changed(check.get(), &SystemCheck::changed);
    QElapsedTimer timer;
    timer.start();
    run();
    const auto sites = item(Subject::Sites, SourceGroup::Web);
    EXPECT_GT(sites.total, 100);
    EXPECT_EQ(sites.done, sites.total);
    EXPECT_GT(answers.count(), sites.total);
    EXPECT_LE(changed.count(), timer.elapsed() / 250 + 5);
}

TEST_F(SystemCheckTest, VerifiesEveryNetwork)
{
    change([](Settings& s) {
        s.torEnabled = s.i2pEnabled = s.ed2kEnabled = true;
        s.serverLists = {{QStringLiteral("One"), QStringLiteral("https://a.org/server.met"), true, {}}};
    });
    {
        const QMutexLocker lock(&http->mutex);
        http->answers[QStringLiteral("https://a.org/server.met")].body = serverMet({{0x5DB8D822, 4242, QStringLiteral("One"), {}}});
        http->answers[QStringLiteral("https://a.org/server.met")].status = 200;
        http->answers[QStringLiteral("http://")].status = 200;
    }
    run();
    EXPECT_EQ(item(Subject::Tor).state, State::Ok);
    EXPECT_EQ(item(Subject::I2p).state, State::Ok);
    EXPECT_EQ(item(Subject::I2p).done, 321);
    EXPECT_EQ(item(Subject::Kad).state, State::Ok);
    EXPECT_EQ(item(Subject::ServerLists).state, State::Ok);
    EXPECT_EQ(item(Subject::Sites, SourceGroup::I2p).state, State::Ok);
}

TEST_F(SystemCheckTest, ReportsWhatDoesNotWork)
{
    change([](Settings& s) { s.i2pEnabled = s.hyphanetEnabled = true; });
    i2p->state.ready = false;
    {
        const QMutexLocker lock(&http->mutex);
        http->answers.clear();
    }
    run();
    EXPECT_EQ(item(Subject::I2p).state, State::Failed);
    EXPECT_EQ(item(Subject::I2p).error->code, ErrorCode::Timeout);
    EXPECT_EQ(item(Subject::Hyphanet).state, State::Failed);
    const auto sites = item(Subject::Sites, SourceGroup::Web);
    EXPECT_EQ(sites.state, State::Failed);
    EXPECT_EQ(sites.problems.size(), sites.total);
    EXPECT_GT(sites.total, 0);
}

TEST_F(SystemCheckTest, FollowsTheIntegratedNodeOfHyphanet)
{
    EXPECT_EQ(hyphanet->starts, 0);
    change([](Settings& s) { s.hyphanetEnabled = true; });
    hyphanet->state.peers = 4;
    {
        const QMutexLocker lock(&http->mutex);
        http->answers[QStringLiteral("http://127.0.0.1:")].body = "<title>Hyphanet</title>";
        http->answers[QStringLiteral("http://127.0.0.1:")].status = 200;
    }
    run();
    EXPECT_EQ(item(Subject::Hyphanet).state, State::Ok);
    EXPECT_EQ(hyphanet->starts, 1);
    {
        const QMutexLocker lock(&hyphanet->mutex);
        hyphanet->state.peers = 0;
    }
    check->refresh();
    EXPECT_EQ(item(Subject::Hyphanet).state, State::Failed);
    change([](Settings& s) { s.torForEverything = true; }); // The node would show the address of the computer.
    EXPECT_FALSE(services->isAllowed(SourceGroup::Hyphanet));
    EXPECT_TRUE(QTest::qWaitFor([&] { return hyphanet->stops == 1; }, 20000));
}

TEST_F(SystemCheckTest, CanBeInterrupted)
{
    change([](Settings& s) { s.i2pEnabled = true; });
    i2p->state.ready = false;
    services->i2p().setPatience(60s);
    check->start(false);
    EXPECT_TRUE(check->isRunning());
    EXPECT_LT(check->progress(), 100);
    QElapsedTimer timer;
    timer.start();
    check->close();
    EXPECT_LT(timer.elapsed(), 1500);
}

TEST_F(SystemCheckTest, OneNetworkIsVerifiedAgainAlone)
{
    change([](Settings& s) { s.torEnabled = s.i2pEnabled = s.ed2kEnabled = false; });
    run();
    const auto before = check->items();
    change([](Settings& s) { s.i2pEnabled = true; });
    QSignalSpy finished(check.get(), &SystemCheck::finished);
    check->restart(Subject::I2p);
    EXPECT_EQ(item(Subject::I2p).state, State::Running);
    EXPECT_EQ(item(Subject::Sites, SourceGroup::Web).state, State::Ok); // Not contacted again.
    ASSERT_TRUE(finished.wait(20000));
    EXPECT_EQ(item(Subject::I2p).state, State::Ok);
    EXPECT_EQ(item(Subject::Tor).state, State::Skipped);
    EXPECT_EQ(check->items().size(), before.size());
    change([](Settings& s) { s.i2pEnabled = false; });
    check->restart(Subject::I2p);
    EXPECT_EQ(item(Subject::I2p).state, State::Skipped);
}

TEST_F(SystemCheckTest, TheAnswerOfAStoppedVerificationIsIgnored)
{
    change([](Settings& s) { s.i2pEnabled = true; });
    i2p->state.ready = false;
    services->i2p().setPatience(60s);
    check->start(false);
    EXPECT_EQ(item(Subject::I2p).state, State::Running);
    change([](Settings& s) { s.i2pEnabled = false; });
    check->restart(Subject::I2p);
    QTest::qWait(900);
    EXPECT_EQ(item(Subject::I2p).state, State::Skipped); // Not "failed".
}

TEST_F(SystemCheckTest, FollowsTheConnections)
{
    change([](Settings& s) { s.i2pEnabled = true; });
    run();
    const auto set = [this](bool ready) {
        const QMutexLocker lock(&i2p->mutex);
        i2p->state.ready = ready;
    };
    set(false);
    check->refresh();
    EXPECT_EQ(item(Subject::I2p).state, State::Failed);
    set(true);
    QSignalSpy changed(check.get(), &SystemCheck::changed);
    check->refresh();
    EXPECT_EQ(item(Subject::I2p).state, State::Ok);
    EXPECT_FALSE(item(Subject::I2p).error);
    check->refresh();
    EXPECT_EQ(changed.count(), 1); // Nothing new.
}

// ---- TrafficMeter -------------------------------------------------------------------------------------------

TEST(TrafficMeterTest, CountsTheRequestsOfTheProgram)
{
    TrafficMeter meter;
    LocalServer server([](const QByteArray&) { return LocalServer::reply(QByteArray(50000, 'x')); });
    CurlHttpClient client([] { return NetworkOptions{}; }, {}, {}, &meter);
    HttpRequest request;
    request.url = server.url(QStringLiteral("/secret?q=words"));
    request.allowPrivate = true;
    ASSERT_TRUE(client.send(request, {}));
    const auto count = meter.count(Channel::Local);
    EXPECT_GE(count.received, 50000U);
    EXPECT_GT(count.sent, 50U);
    EXPECT_GT(count.packetsIn, 0U);
    EXPECT_EQ(count.connections, 1U);
    EXPECT_TRUE(count.packets);
    ASSERT_EQ(meter.journal().size(), 1);
    const auto entry = meter.journal().first();
    EXPECT_EQ(entry.host, QStringLiteral("127.0.0.1")); // Not the words of the search.
    EXPECT_EQ(entry.outcome, QStringLiteral("200"));
    EXPECT_FALSE(entry.failed);
    meter.clearJournal();
    EXPECT_TRUE(meter.journal().isEmpty());
    EXPECT_GT(meter.count(Channel::Local).received, 0U);
}

TEST(TrafficMeterTest, AFailureIsInTheJournal)
{
    TrafficMeter meter;
    CurlHttpClient client([] { return NetworkOptions{}; }, {}, {}, &meter);
    HttpRequest request;
    request.url = QUrl(QStringLiteral("http://127.0.0.1:1/"));
    request.allowPrivate = true;
    EXPECT_FALSE(client.send(request, {}));
    ASSERT_EQ(meter.journal().size(), 1);
    EXPECT_TRUE(meter.journal().first().failed);
}

TEST(TrafficMeterTest, TheJournalIsLimitedAndEnginesGiveTheirTotals)
{
    TrafficMeter meter;
    for (int i = 0; i < 5000; ++i) {
        meter.add({QDateTime::currentDateTime(), Channel::Https, QString::number(i), {}, 1, 1, 1, false});
    }
    EXPECT_LT(meter.journal().size(), 5000);
    EXPECT_EQ(meter.journal().first().host, QStringLiteral("4999"));
    meter.connected(Channel::Tor);
    meter.set(Channel::Tor, {.received = 10, .sent = 20});
    EXPECT_EQ(meter.count(Channel::Tor).received, 10U);
    EXPECT_EQ(meter.count(Channel::Tor).connections, 1U);
}

TEST(TrafficMeterTest, EveryChannelHasItsOwnName)
{
    QSet<QString> names;
    for (int i = 0; i < kChannels; ++i) {
        names.insert(channelId(Channel(i)));
    }
    EXPECT_EQ(names.size(), kChannels);
}
