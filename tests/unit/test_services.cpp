/// Orchestration: engine, secrets and composition of the application.
#include "TestSupport.h"

#include <QUuid>

using namespace ::testing;
using namespace mse;
using namespace mse::testing_support;
using namespace std::chrono_literals;

// ---- SearchEngine -------------------------------------------------------------------------------------------

class EngineTest : public Test
{
protected:
    using Answer = std::function<Result<QList<SearchResult>>(const SearchContext&)>;

    void SetUp() override
    {
        ON_CALL(factory, create).WillByDefault([this](SourceKind) {
            auto provider = std::make_unique<NiceMock<MockProvider>>();
            ON_CALL(*provider, search).WillByDefault([this](const SearchContext& context) { return answer(context); });
            return provider;
        });
        query.text = QStringLiteral("x");
    }
    void run(const QList<Source>& sources)
    {
        QSignalSpy finished(&engine, &SearchEngine::finished);
        engine.start(query, {}, sources);
        ASSERT_TRUE(finished.wait(5000));
        EXPECT_FALSE(engine.isRunning());
        EXPECT_EQ(engine.outcomes().size(), sources.size());
    }

    NiceMock<MockProviderFactory> factory;
    NiceMock<MockSecretStore> secrets;
    SearchEngine engine{factory, secrets};
    SearchQuery query;
    Answer answer = [](const SearchContext& context) {
        const QByteArray url = "https://" + context.source.id.toUtf8() + ".org/";
        return QList<SearchResult>{makeResult("x", url.constData(), context.source.id.toUtf8().constData())};
    };
};

TEST_F(EngineTest, OneFailureDoesNotHideTheOthers)
{
    answer = [good = answer](const SearchContext& context) -> Result<QList<SearchResult>> {
        return context.source.id == QLatin1String("bad") ? fail(ErrorCode::Network, QStringLiteral("down")) : good(context);
    };
    run({makeSource("a"), makeSource("bad"), makeSource("b")});
    EXPECT_EQ(engine.results().size(), 2);
    const auto bad = std::ranges::find(engine.outcomes(), QStringLiteral("bad"), &SourceOutcome::sourceId);
    ASSERT_TRUE(bad->error);
    EXPECT_EQ(bad->error->message, QStringLiteral("down"));
}

TEST_F(EngineTest, FinishesWithoutSource)
{
    run({});
    EXPECT_TRUE(engine.results().isEmpty());
}

TEST_F(EngineTest, SourcesRunInParallelWithinTheLimit)
{
    std::atomic<int> active{0};
    std::atomic<int> most{0};
    answer = [&](const SearchContext&) {
        const int now = ++active;
        for (int seen = most; now > seen && !most.compare_exchange_weak(seen, now);) {
        }
        QThread::msleep(40);
        --active;
        return QList<SearchResult>{};
    };
    engine.setOptions({3, 3, 60s});
    QList<Source> sources;
    for (int i = 0; i < 9; ++i) {
        sources.append(makeSource(QByteArray("s" + QByteArray::number(i)).constData()));
    }
    run(sources);
    EXPECT_EQ(most, 3);
}

TEST_F(EngineTest, ASourceThatFailsIsPausedThenTriedAgain)
{
    std::atomic<int> calls{0};
    answer = [&calls](const SearchContext&) -> Result<QList<SearchResult>> {
        ++calls;
        return fail(ErrorCode::Timeout, QStringLiteral("slow"));
    };
    engine.setOptions({8, 2, 1s});
    run({makeSource("a")});
    EXPECT_FALSE(engine.isPaused(QStringLiteral("a")));
    run({makeSource("a")});
    EXPECT_TRUE(engine.isPaused(QStringLiteral("a")));
    run({makeSource("a")});
    EXPECT_EQ(calls, 2);
    QTest::qWait(1050);
    EXPECT_FALSE(engine.isPaused(QStringLiteral("a")));
    run({makeSource("a")});
    EXPECT_EQ(calls, 3);
}

TEST_F(EngineTest, MissingCredentialsDoNotPause)
{
    answer = [](const SearchContext&) -> Result<QList<SearchResult>> { return fail(ErrorCode::Auth, {}); };
    engine.setOptions({8, 1, 60s});
    run({makeSource("a")});
    EXPECT_FALSE(engine.isPaused(QStringLiteral("a")));
}

TEST_F(EngineTest, CredentialsAreReadForTheHostOfTheSource)
{
    Source source = makeSource("a");
    source.auth = QStringLiteral("basic");
    EXPECT_CALL(secrets, read(QStringLiteral("source:a@example.org"))).WillOnce(Return(Credentials{QStringLiteral("bob"), {}}));
    QString user;
    answer = [&user](const SearchContext& context) {
        user = context.credentials.user;
        return QList<SearchResult>{};
    };
    run({source, makeSource("without-account")});
    EXPECT_TRUE(user == QLatin1String("bob") || user.isEmpty());
}

TEST_F(EngineTest, ACancelledSearchIsForgotten)
{
    std::atomic<bool> stopped{false};
    answer = [&stopped](const SearchContext& context) {
        while (!context.stop.stop_requested()) {
            QThread::msleep(5);
        }
        stopped = true;
        return QList<SearchResult>{makeResult("late", "https://late.org/")};
    };
    QSignalSpy finished(&engine, &SearchEngine::finished);
    engine.start(query, {}, {makeSource("a")});
    EXPECT_TRUE(engine.isRunning());
    engine.cancel();
    EXPECT_FALSE(engine.isRunning());
    EXPECT_EQ(finished.count(), 1);
    EXPECT_TRUE(QTest::qWaitFor([&] { return stopped.load(); }, 2000));
    QTest::qWait(30);
    EXPECT_TRUE(engine.results().isEmpty());
    EXPECT_TRUE(engine.outcomes().isEmpty());
}

// ---- Secrets ------------------------------------------------------------------------------------------------

TEST(SecretStoreTest, TheMemoryForgetsAnEmptyEntry)
{
    MemorySecretStore store;
    EXPECT_FALSE(store.isPersistent());
    ASSERT_TRUE(store.write(QStringLiteral("k"), {QStringLiteral("u"), QStringLiteral("p")}));
    EXPECT_EQ(store.read(QStringLiteral("k"))->password, QStringLiteral("p"));
    ASSERT_TRUE(store.write(QStringLiteral("k"), {}));
    EXPECT_TRUE(store.read(QStringLiteral("k"))->isEmpty());
}

TEST(SecretStoreTest, ClearForgetsEverything)
{
    MemorySecretStore store;
    ASSERT_TRUE(store.write(QStringLiteral("a"), {{}, QStringLiteral("1")}));
    ASSERT_TRUE(store.write(QStringLiteral("b"), {{}, QStringLiteral("2")}));
    ASSERT_TRUE(store.clear());
    EXPECT_TRUE(store.read(QStringLiteral("a"))->isEmpty());
    EXPECT_TRUE(store.read(QStringLiteral("b"))->isEmpty());
}

TEST(SecretStoreTest, AnotherHostDoesNotGetTheSecret)
{
    Source source = makeSource("a");
    const QString key = SecretStore::keyFor(source);
    source.url = QStringLiteral("https://evil.org/");
    EXPECT_NE(SecretStore::keyFor(source), key);
}

TEST(SecretStoreTest, WithoutADesktopTheMemoryIsUsed)
{
    EXPECT_FALSE(SecretStore::create()->isPersistent()); // main.cpp disabled the session bus.
}

// ---- Services -----------------------------------------------------------------------------------------------

class ServicesTest : public DirectoryTest
{
protected:
    void SetUp() override
    {
        DirectoryTest::SetUp();
        auto http = std::make_unique<StubHttpClient>();
        network = http->state;
        auto engine = std::make_unique<FakeEd2k>();
        ed2k = engine->state;
        auto onion = std::make_unique<FakeTor>();
        tor = onion->state;
        services = std::make_unique<Services>(paths(), Services::Dependencies{std::move(http), std::make_unique<MemorySecretStore>(), std::move(engine), std::move(onion), nullptr, nullptr, {}});
        change([](Settings& settings) { settings.catalogUrls = {QStringLiteral("https://catalog.org/sources.json")}; });
        change([this](Settings& settings) { settings.downloadFolder = at(QStringLiteral("done")); });
    }
    void change(const std::function<void(Settings&)>& edit)
    {
        auto settings = services->settings();
        edit(settings);
        ASSERT_TRUE(services->setSettings(settings));
    }
    [[nodiscard]] int count(const std::function<bool(const Source&)>& predicate, const SearchQuery& query = {}) const
    {
        const auto sources = services->sourcesFor(query);
        return int(std::ranges::count_if(sources, predicate));
    }

    std::shared_ptr<StubHttpClient::State> network;
    std::shared_ptr<FakeEd2k::State> ed2k;
    std::shared_ptr<FakeTor::State> tor;
    std::unique_ptr<Services> services;
};

TEST_F(ServicesTest, ASubjectUsesEverySourceThatIsAllowed)
{
    SearchQuery query;
    query.text = QStringLiteral("aspirin");
    query.topic = QStringLiteral("medicine");
    const auto medicine = [](const Source& source) { return source.topic == QLatin1String("medicine"); };
    const auto others = [&](const Source& source) { return !medicine(source); };
    const auto disabled = [&](const Source& source) { return !source.enabled; };
    const auto onion = [](const Source& source) { return source.isOnion(); };
    EXPECT_GT(count(medicine, query), 10);
    EXPECT_GT(count(disabled, query), 0);
    EXPECT_EQ(count(others, query), 0);
    EXPECT_EQ(count(onion, query), 0); // Tor was not accepted.
    change([](Settings& settings) { settings.torEnabled = true; });
    EXPECT_GT(count(onion, query), 0);
}

TEST_F(ServicesTest, TheSettingsChooseTheSources)
{
    const auto onion = [](const Source& source) { return source.isOnion(); };
    const auto peers = [](const Source& source) { return source.kind == SourceKind::Ed2k; };
    const auto link = [](const Source& source) { return source.kind == SourceKind::Link; };
    const auto unverified = [](const Source& source) { return source.rights == QLatin1String("unverified"); };
    EXPECT_EQ(count(onion) + count(peers), 0); // Nothing without a decision of the user.
    EXPECT_GT(count(link), 0);
    EXPECT_GT(count(unverified), 0);
    change([](Settings& s) {
        s.torEnabled = s.ed2kEnabled = true;
        s.hideUnverified = true;
        s.showLinks = false;
    });
    EXPECT_EQ(count(link) + count(unverified), 0);
    change([](Settings& s) { s.hideUnverified = false; });
    EXPECT_GT(count(onion), 0);
    EXPECT_EQ(count(peers), 1);
    change([](Settings& s) { s.torForEverything = true; });
    EXPECT_EQ(count(peers), 0); // It would show the address of the computer.
}

TEST_F(ServicesTest, TheQueryChoosesTheFamily)
{
    SearchQuery query;
    query.groups = {QStringLiteral("abandonware")};
    EXPECT_GT(count([](const Source&) { return true; }, query), 0);
    EXPECT_EQ(count([](const Source& source) { return source.group != SourceGroup::Abandonware; }, query), 0);
}

TEST_F(ServicesTest, CatalogsAreSynchronized)
{
    EXPECT_TRUE(services->isSyncDue());
    network->answers[QStringLiteral("https://catalog.org/")] = {200, {}, {}, writeCatalog({makeSource("fresh")})};
    EXPECT_EQ(services->storeCatalogs(services->downloadCatalogs()), QStringList(QStringLiteral("sources.json: 1 sources")));
    EXPECT_NE(services->sources().find(QStringLiteral("fresh")), nullptr);
    EXPECT_FALSE(services->isSyncDue());
    change([](Settings& s) { s.lastSync = s.lastSync.addDays(-8); });
    EXPECT_TRUE(services->isSyncDue());
    change([](Settings& s) { s.syncDays = 0; });
    EXPECT_FALSE(services->isSyncDue());
}

TEST_F(ServicesTest, ACatalogNeedsHttpsAndAFailureChangesNothing)
{
    const auto before = services->sources().sources().size();
    change([](Settings& s) { s.catalogUrls = {QStringLiteral("http://catalog.org/a.json"), QStringLiteral("https://down.org/b.json")}; });
    const auto lines = services->storeCatalogs(services->downloadCatalogs());
    EXPECT_EQ(lines.size(), 2);
    EXPECT_TRUE(lines[0].contains(QLatin1String("https")));
    EXPECT_EQ(services->sources().sources().size(), before);
    EXPECT_FALSE(services->isSyncDue()); // No immediate retry at each start.
}

TEST_F(ServicesTest, EachLinkGoesToItsEngine)
{
    auto& downloads = services->downloads();
    const QUrl ed2kFile = ed2kLink(QString(32, u'a'), QStringLiteral("a.pdf"), 5);
    EXPECT_EQ(downloads.add(ed2kFile).error().code, ErrorCode::Unavailable); // Not accepted by the user.
    change([](Settings& s) {
        s.ed2kEnabled = true;
        s.serverLists = {{QStringLiteral("L"), QStringLiteral("https://list.org/server.met"), true, {}}};
    });
    network->answers[QStringLiteral("https://list.org/")] = {200, {}, {}, serverMet({{0x08080808, 4661, {}, {}}})};
    EXPECT_TRUE(downloads.add(ed2kFile)) << errorOf(downloads.add(ed2kFile));
    EXPECT_EQ(ed2k->links.value(0), linkText(ed2kFile));
    EXPECT_EQ(ed2k->servers.size(), 1);
    EXPECT_EQ(downloads.add(QUrl(QStringLiteral("https://t.org/x.torrent"))).error().code, ErrorCode::Network); // Asked to the stub.
    network->answers[QStringLiteral("https://f.org/")] = {200, {}, {}, "content"};
    ASSERT_TRUE(downloads.add(QUrl(QStringLiteral("https://f.org/book.pdf"))));
    ASSERT_TRUE(QTest::qWaitFor([&] { return downloads.transfers().value(0).isComplete(); }, 3000));
    EXPECT_EQ(readFile(at(QStringLiteral("done/book.pdf"))), "content");
    change([](Settings& s) { s.torForEverything = true; });
    EXPECT_FALSE(ed2k->status.kadRunning);
    EXPECT_EQ(downloads.add(ed2kFile).error().code, ErrorCode::Blocked);
    EXPECT_EQ(downloads.add(magnetLink(QString(40, u'a'), {})).error().code, ErrorCode::Blocked);
}

TEST_F(ServicesTest, OnlyOneProcessDownloads)
{
    ASSERT_TRUE(services->downloads().resumeSession());
    Services second(paths(), Services::Dependencies{std::make_unique<StubHttpClient>(), std::make_unique<MemorySecretStore>(), nullptr, nullptr, nullptr, nullptr, {}});
    EXPECT_EQ(second.downloads().resumeSession().error().code, ErrorCode::Unavailable);
    EXPECT_EQ(second.downloads().add(QUrl(QStringLiteral("https://a.org/a.pdf"))).error().code, ErrorCode::Unavailable);
}

TEST_F(ServicesTest, TorStopsWhenItIsDisabled)
{
    change([](Settings& s) { s.torEnabled = true; });
    EXPECT_EQ(services->tor().port(), quint16{43210});
    change([](Settings& s) { s.torEnabled = false; });
    EXPECT_EQ(tor->commands.last(), "SETCONF DisableNetwork=1");
    services->close();
    EXPECT_TRUE(tor->joined);
}

TEST_F(ServicesTest, TorIsVerifiedByTheTorProject)
{
    const QString check = QStringLiteral("https://check.torproject.org/");
    network->answers[check] = {200, {}, {}, R"({"IsTor": true, "IP": "185.1.2.3"})"};
    EXPECT_EQ(services->checkTor(), QStringLiteral("185.1.2.3"));
    EXPECT_TRUE(network->requests.last().viaTor);
    network->answers[check] = {200, {}, {}, R"({"IsTor": false, "IP": "1.2.3.4"})"};
    EXPECT_EQ(services->checkTor().error().code, ErrorCode::Blocked);
}

TEST_F(ServicesTest, ThePasswordsAreNeverInTheSettings)
{
    ASSERT_TRUE(services->secrets().write(QStringLiteral("source"), {{}, QStringLiteral("very-secret")}));
    change([](Settings& s) { s.torEnabled = true; });
    for (const auto& directory_ : {paths().config, paths().data}) {
        for (const auto& file : QDir(directory_).entryInfoList(QDir::Files)) {
            EXPECT_FALSE(readFile(file.filePath())->contains("very-secret")) << file.filePath().toStdString();
        }
    }
}

TEST_F(ServicesTest, SearchesFromEndToEnd)
{
    Source source = makeSource("only", SourceKind::Json, "https://only.org/?q={query}&n={limit}");
    source.options = json(R"({"fields": {"title": "t", "url": "u"}})");
    source.group = SourceGroup::Ebook;
    ASSERT_TRUE(services->sources().save(source));
    QStringList others;
    for (const auto& other : services->sources().sources()) {
        others.append(other.id == source.id ? QStringLiteral("nothing") : other.id);
    }
    ASSERT_TRUE(services->sources().setEnabled(others, false));
    network->answers[QStringLiteral("https://only.org/")] = {200, {}, {}, R"([{"t": "Book", "u": "https://only.org/1"}, {"t": "Bad book", "u": "https://only.org/2"}])"};
    change([](Settings& s) {
        s.resultsPerSource = 33;
        s.excludedWords = {QStringLiteral("bad")};
    });
    SearchQuery query;
    query.text = QStringLiteral("verne");
    QSignalSpy finished(&services->engine(), &SearchEngine::finished);
    services->search(query);
    ASSERT_TRUE(finished.wait(5000));
    ASSERT_EQ(services->engine().results().size(), 1);
    EXPECT_EQ(network->requests.last().url, QUrl(QStringLiteral("https://only.org/?q=verne&n=33")));
}
