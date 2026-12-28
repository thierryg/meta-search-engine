/// @file test_searches.cpp
/// Complete searches, from the criteria to the ordered list, for every type of content, every
/// family of sources, every filter and every way to read a site.
#include "TestSupport.h"

#include <QJsonArray>

using namespace mse;
using namespace mse::testing_support;
using namespace ::testing;

namespace {

/// Program with one source for each family, and one file of each type in each source.
class SearchTest : public DirectoryTest
{
protected:
    void SetUp() override
    {
        DirectoryTest::SetUp();
        auto http = std::make_unique<StubHttpClient>();
        network = http->state;
        auto engine = std::make_unique<FakeEd2k>();
        ed2k = engine->state;
        ed2k->status.servers = 1;
        auto model = std::make_unique<FakeLlm>();
        llm = model->state;
        services = std::make_unique<Services>(paths(), Services::Dependencies{std::move(http), std::make_unique<MemorySecretStore>(), std::move(engine),
                                                                              std::make_unique<FakeTor>(), std::move(model), nullptr, {}});
        change([this](Settings& settings) {
            settings.downloadFolder = at(QStringLiteral("done"));
            settings.torEnabled = settings.ed2kEnabled = settings.agentsEnabled = true;
            settings.serverLists.clear();
        });
        QStringList ids;
        for (const auto& source : services->sources().sources()) {
            ids.append(source.id);
        }
        ASSERT_TRUE(services->sources().setEnabled(ids, false));
    }
    void change(const std::function<void(Settings&)>& edit)
    {
        auto settings = services->settings();
        edit(settings);
        ASSERT_TRUE(services->setSettings(settings));
    }
    /// Source that returns one file of each type.
    Source addSource(SourceGroup group)
    {
        const bool onion = group == SourceGroup::Onion;
        const QString name = QStringLiteral("test-") + groupId(group);
        Source source = makeSource(name.toLatin1());
        source.group = group;
        source.url = (onion ? QStringLiteral("http://%1/?q={query}").arg(QLatin1String(kOnion)) : QStringLiteral("https://%1.example.org/?q={query}").arg(name));
        source.options = json(R"({"fields": {"title": "t", "url": "u", "size": "s", "date": "d", "formats": "f", "seeders": "n", "language": "l"}})");
        source.enabled = true;
        QJsonArray items;
        int number = 0;
        for (const auto category : allCategories()) {
            const QString format = extensionsOf(category).first();
            ++number;
            items.append(QJsonObject{{QStringLiteral("t"), categoryId(category) + u' ' + groupId(group)}, {QStringLiteral("u"), QStringLiteral("https://files.example.org/%1/%2.%3").arg(name).arg(number).arg(format)},
                                     {QStringLiteral("s"), number * 1048576}, {QStringLiteral("d"), QStringLiteral("20%1-06-01").arg(10 + number)}, {QStringLiteral("f"), format}, {QStringLiteral("n"), number}});
        }
        EXPECT_TRUE(services->sources().save(source));
        network->answers[source.url.section(u'?', 0, 0)] = {200, {}, {}, QJsonDocument(items).toJson()};
        return source;
    }
    [[nodiscard]] QList<SearchResult> run(const SearchQuery& query)
    {
        QSignalSpy finished(&services->engine(), &SearchEngine::finished);
        services->search(query);
        EXPECT_TRUE(!finished.isEmpty() || finished.wait(5000));
        return services->engine().results();
    }
    static SearchQuery words()
    {
        SearchQuery query;
        query.text = QStringLiteral("test");
        return query;
    }

    std::shared_ptr<StubHttpClient::State> network;
    std::shared_ptr<FakeEd2k::State> ed2k;
    std::shared_ptr<FakeLlm::State> llm;
    std::unique_ptr<Services> services;
};

// ---- Every type of content, in every family -----------------------------------------------------------------

std::string nameOf(Category category) { return categoryId(category).toStdString(); }
std::string nameOf(SourceGroup group) { return groupId(group).toStdString(); }

class TypeAndFamilyTest : public SearchTest, public WithParamInterface<std::tuple<Category, SourceGroup>>
{
};

TEST_P(TypeAndFamilyTest, OnlyThisTypeOfThisFamilyIsFound)
{
    const auto [category, group] = GetParam();
    addSource(group);
    addSource(group == SourceGroup::Web ? SourceGroup::Media : SourceGroup::Web); // Must stay silent.
    SearchQuery query = words();
    query.categories = category;
    query.groups = {groupId(group)};
    const auto results = run(query);
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results.first().category, category);
    EXPECT_EQ(results.first().title, categoryId(category) + u' ' + groupId(group));
    ASSERT_EQ(network->requests.size(), 1);
    EXPECT_EQ(network->requests.first().viaTor, group == SourceGroup::Onion);
}

INSTANTIATE_TEST_SUITE_P(Matrix, TypeAndFamilyTest,
    Combine(Values(Category::Audio, Category::Video, Category::Archive, Category::Application, Category::Document),
            Values(SourceGroup::Web, SourceGroup::Media, SourceGroup::Software, SourceGroup::Ebook, SourceGroup::Abandonware, SourceGroup::Torrent, SourceGroup::Onion)),
    [](const TestParamInfo<std::tuple<Category, SourceGroup>>& item) { return nameOf(std::get<0>(item.param)) + "_" + nameOf(std::get<1>(item.param)); });

/// Each known file extension leads to its type, and to its type only.
class ExtensionTest : public TestWithParam<Category>
{
};

TEST_P(ExtensionTest, EachExtensionPassesItsFilterOnly)
{
    for (const auto& extension : extensionsOf(GetParam())) {
        SearchResult result = makeResult("File", "https://a.org/f");
        result.formats = {extension};
        result.category = categoryOfExtension(extension);
        for (const auto category : allCategories()) {
            SearchQuery query;
            query.categories = category;
            EXPECT_EQ(ResultAggregator::accepts(result, query, {}), category == GetParam()) << extension.toStdString();
        }
        SearchQuery query;
        query.extensions = {extension};
        EXPECT_TRUE(ResultAggregator::accepts(result, query, {})) << extension.toStdString();
        query.extensions = {QStringLiteral("other")};
        EXPECT_FALSE(ResultAggregator::accepts(result, query, {})) << extension.toStdString();
    }
}
INSTANTIATE_TEST_SUITE_P(Types, ExtensionTest, Values(Category::Audio, Category::Video, Category::Archive, Category::Application, Category::Document),
                         [](const TestParamInfo<Category>& item) { return nameOf(item.param); });

// ---- Every filter -------------------------------------------------------------------------------------------

struct CriterionCase
{
    const char* name;
    std::function<void(SearchQuery&)> edit;
    int expected; ///< Among five files of 1 to 5 MiB, of 2011 to 2015.
};
void PrintTo(const CriterionCase& item, std::ostream* stream) { *stream << item.name; }

class CriterionTest : public SearchTest, public WithParamInterface<CriterionCase>
{
};

TEST_P(CriterionTest, IsApplied)
{
    addSource(SourceGroup::Web);
    SearchQuery query = words();
    GetParam().edit(query);
    EXPECT_EQ(run(query).size(), GetParam().expected);
}

INSTANTIATE_TEST_SUITE_P(Filters, CriterionTest, Values(
    CriterionCase{"Nothing", [](SearchQuery&) {}, 5},
    CriterionCase{"TwoTypes", [](SearchQuery& q) { q.categories = Category::Audio | Category::Video; }, 2},
    CriterionCase{"MinSize", [](SearchQuery& q) { q.minSize = 3 << 20; }, 3},
    CriterionCase{"MaxSize", [](SearchQuery& q) { q.maxSize = 2 << 20; }, 2},
    CriterionCase{"BothSizes", [](SearchQuery& q) { q.minSize = 2 << 20; q.maxSize = 4 << 20; }, 3},
    CriterionCase{"After", [](SearchQuery& q) { q.after = QDate(2014, 1, 1); }, 2},
    CriterionCase{"Before", [](SearchQuery& q) { q.before = QDate(2012, 12, 31); }, 2},
    CriterionCase{"Period", [](SearchQuery& q) { q.after = QDate(2012, 1, 1); q.before = QDate(2014, 12, 31); }, 3},
    CriterionCase{"ExcludedWord", [](SearchQuery& q) { q.excluded = {QStringLiteral("AUDIO")}; }, 4},
    CriterionCase{"ExcludedWords", [](SearchQuery& q) { q.excluded = {QStringLiteral("audio"), QStringLiteral("video")}; }, 3},
    CriterionCase{"Impossible", [](SearchQuery& q) { q.minSize = 1 << 30; }, 0},
    CriterionCase{"OtherFamily", [](SearchQuery& q) { q.groups = {QStringLiteral("torrent")}; }, 0},
    CriterionCase{"Everything", [](SearchQuery& q) {
        q.categories = Category::Document; q.minSize = 1; q.maxSize = 1 << 30; q.after = QDate(2000, 1, 1); q.before = QDate(2030, 1, 1); q.excluded = {QStringLiteral("zzz")}; }, 1}),
    caseName<CriterionCase>);

struct OrderCase
{
    const char* name;
    std::function<double(const SearchResult&)> value;
};
void PrintTo(const OrderCase& item, std::ostream* stream) { *stream << item.name; }

class OrderTest : public SearchTest, public WithParamInterface<OrderCase>
{
};

TEST_P(OrderTest, TheQueryChoosesTheOrder)
{
    addSource(SourceGroup::Web);
    SearchQuery query = words();
    query.sortBy = QLatin1String(GetParam().name);
    const auto results = run(query);
    ASSERT_EQ(results.size(), 5);
    EXPECT_TRUE(std::ranges::is_sorted(results, std::ranges::greater(), GetParam().value));
}
INSTANTIATE_TEST_SUITE_P(Orders, OrderTest, Values(
    OrderCase{"size", [](const SearchResult& r) { return double(r.size); }}, OrderCase{"date", [](const SearchResult& r) { return double(r.date.toSecsSinceEpoch()); }},
    OrderCase{"seeders", [](const SearchResult& r) { return double(r.seeders); }}, OrderCase{"relevance", [](const SearchResult& r) { return r.score; }}), caseName<OrderCase>);

// ---- Several families at once -------------------------------------------------------------------------------

TEST_F(SearchTest, EveryFamilyAnswersTheSameSearch)
{
    int families = 0;
    for (const auto group : allGroups()) {
        if (group != SourceGroup::Emule && group != SourceGroup::Ai) {
            addSource(group);
            ++families;
        }
    }
    auto file = makeResult("shared.epub", "");
    file.hash = QString(32, u'a');
    file.size = 5000;
    ed2k->results = {file};
    ASSERT_TRUE(services->sources().setEnabled({QStringLiteral("ed2k-kad")}, true));
    EXPECT_EQ(run(words()).size(), families * 5 + 1);

    SearchQuery two = words();
    two.groups = {QStringLiteral("torrent"), QStringLiteral("ebook")};
    EXPECT_EQ(run(two).size(), 10);
}

TEST_F(SearchTest, NoNetworkIsUsedWithoutTheAgreement)
{
    addSource(SourceGroup::Onion);
    ASSERT_TRUE(services->sources().setEnabled({QStringLiteral("ed2k-kad"), QStringLiteral("agent-microsoft-learn")}, true));
    change([](Settings& settings) { settings.torEnabled = settings.ed2kEnabled = settings.agentsEnabled = false; });
    for (const auto group : {SourceGroup::Onion, SourceGroup::Emule, SourceGroup::Ai}) {
        EXPECT_FALSE(services->isAllowed(group));
        EXPECT_EQ(services->enabledIn(group), 1);
    }
    EXPECT_TRUE(run(words()).isEmpty());
    EXPECT_TRUE(network->requests.isEmpty());
    EXPECT_TRUE(ed2k->query.text.isEmpty());
}

TEST_F(SearchTest, EmuleSearchesAndDownloadsOnTheSameNetwork)
{
    auto file = makeResult("linux.iso", "");
    file.hash = QString(32, u'b');
    file.size = 700 << 20;
    file.seeders = 9;
    ed2k->results = {file};
    ASSERT_TRUE(services->sources().setEnabled({QStringLiteral("ed2k-kad")}, true));
    SearchQuery query = words();
    query.groups = {QStringLiteral("emule")};
    query.categories = Category::Archive | Category::Application;
    const auto results = run(query);
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(ed2k->query.categories, query.categories);
    const QUrl link = ed2kLink(results.first().hash, results.first().title, results.first().size);
    ASSERT_TRUE(services->downloads().add(link));
    ASSERT_EQ(ed2k->links.size(), 1);
    EXPECT_TRUE(ed2k->links.first().contains(QString(32, u'b'), Qt::CaseInsensitive));
}

TEST_F(SearchTest, AnAgentIsASourceLikeTheOthers)
{
    addSource(SourceGroup::Web);
    Source agent = makeSource("user-agent", SourceKind::Agent, "https://agent.example.org");
    agent.group = SourceGroup::Ai;
    agent.origin = SourceOrigin::User;
    agent.enabled = true;
    agent.options = {{QStringLiteral("protocol"), QStringLiteral("perplexity")}};
    ASSERT_TRUE(services->sources().save(agent));
    // The same page as the first result of the site, and a new one.
    network->answers[QStringLiteral("https://agent.example.org/search")] = {200, {}, {}, QJsonDocument(QJsonObject{{QStringLiteral("results"), QJsonArray{
        QJsonObject{{QStringLiteral("url"), QStringLiteral("https://files.example.org/test-web/1.%1").arg(extensionsOf(allCategories().first()).first())}, {QStringLiteral("title"), QStringLiteral("Known")}},
        QJsonObject{{QStringLiteral("url"), QStringLiteral("https://new.example.org/page")}, {QStringLiteral("title"), QStringLiteral("New page")}}}}}).toJson()};
    const auto results = run(words());
    EXPECT_EQ(results.size(), 6);
    EXPECT_FALSE(results.first().alsoIn.isEmpty()); // Found twice, so it comes first.
    EXPECT_EQ(services->agentUsage().usage(QStringLiteral("user-agent")).requests, 1);
}

// ---- Search in plain words ----------------------------------------------------------------------------------

TEST_F(SearchTest, ASentenceIsReadThenRankedByTheLocalModel)
{
    addSource(SourceGroup::Ebook);
    EXPECT_FALSE(services->assistant().canRank());
    EXPECT_TRUE(services->assistantModel().isEmpty());
    const auto& catalog = modelCatalog();
    const auto large = std::ranges::find(catalog, true, &LocalModel::ranks);
    ASSERT_NE(large, catalog.end());
    QDir().mkpath(services->models().directory());
    ASSERT_TRUE(writeFile(services->models().directory() + u'/' + large->id + QStringLiteral(".gguf"), "x"));
    EXPECT_EQ(services->assistantModel(), large->name);
    llm->answers = {QStringLiteral(R"({"types": [], "words": "test", "place": "any"})"), QStringLiteral(R"({"best": [3]})")};
    const auto assistant = services->assistant();
    const auto plan = assistant.understand(QStringLiteral("test files of less than 4 MB"));
    ASSERT_TRUE(plan.byModel) << plan.problem.toStdString();
    const auto results = run(plan.query);
    EXPECT_EQ(results.size(), 4);
    const auto ranked = assistant.rank(plan.query, results);
    ASSERT_TRUE(ranked) << errorOf(ranked);
    EXPECT_EQ(ranked->first().title, results[2].title);
    EXPECT_TRUE(ranked->first().chosen);
    EXPECT_TRUE(network->requests.size() == 1); // The sentence stayed on this computer.
}

TEST_F(SearchTest, ACloudAgentIsTheAssistantOnlyAfterTheAgreement)
{
    change([](Settings& settings) {
        settings.agentsEnabled = false;
        settings.assistantModel = QStringLiteral("agent-claude");
    });
    EXPECT_TRUE(services->assistantModel().isEmpty());
    EXPECT_FALSE(services->assistant().understand(QStringLiteral("Zola")).byModel);
    EXPECT_TRUE(network->requests.isEmpty());
    change([](Settings& settings) { settings.agentsEnabled = true; });
    const Source claude = *services->sources().find(QStringLiteral("agent-claude"));
    ASSERT_TRUE(services->setAccount(claude, {{}, QStringLiteral("k")}));
    network->answers[claude.url] = {200, {}, {}, R"({"stop_reason": "end_turn", "content": [{"type": "text", "text": "{\"words\": \"zola\"}"}]})"};
    EXPECT_TRUE(services->assistant().understand(QStringLiteral("Zola")).byModel);
    EXPECT_TRUE(services->assistantModel().contains(claude.name));
}

// ---- Every way to read a site -------------------------------------------------------------------------------

struct FormatCase
{
    const char* name;
    SourceKind kind;
    const char* options;
    const char* body;
};
void PrintTo(const FormatCase& item, std::ostream* stream) { *stream << item.name; }

class FormatTest : public SearchTest, public WithParamInterface<FormatCase>
{
};

TEST_P(FormatTest, GivesTheSameResult)
{
    Source source = makeSource("format", GetParam().kind, "https://format.example.org/?q={query}");
    source.options = json(GetParam().options);
    source.enabled = true;
    ASSERT_TRUE(services->sources().save(source));
    network->answers[QStringLiteral("https://format.example.org/")] = {200, {}, {}, GetParam().body};
    const auto results = run(words());
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results.first().title, QStringLiteral("Vingt mille lieues"));
    EXPECT_EQ(results.first().url, QUrl(QStringLiteral("https://pages.example.org/a")));
}
INSTANTIATE_TEST_SUITE_P(Kinds, FormatTest, Values(
    FormatCase{"Json", SourceKind::Json, R"({"fields": {"title": "t", "url": "u"}})", R"([{"t": "Vingt mille lieues", "u": "https://pages.example.org/a"}])"},
    FormatCase{"Rss", SourceKind::Feed, "{}", "<rss><channel><item><title>Vingt mille lieues</title><link>https://pages.example.org/a</link></item></channel></rss>"},
    FormatCase{"Atom", SourceKind::Feed, "{}", "<feed xmlns='http://www.w3.org/2005/Atom'><entry><title>Vingt mille lieues</title><link href='https://pages.example.org/a'/></entry></feed>"}),
    caseName<FormatCase>);

// ---- Every shipped source -----------------------------------------------------------------------------------

/// The words of the user reach every site of the catalogs, encoded, and nothing else does.
TEST_F(SearchTest, EverySourceOfTheCatalogsReceivesTheWords)
{
    SearchQuery query;
    query.text = QStringLiteral("zq\u00e9 7&x");
    query.limit = 10;
    int count = 0;
    for (const auto& source : services->sources().sources()) {
        if (source.kind == SourceKind::Ed2k || source.kind == SourceKind::Agent) {
            continue;
        }
        const QByteArray address = buildUrl(source, query, {}).toEncoded();
        const QByteArray body = QJsonDocument(source.options).toJson();
        EXPECT_TRUE(address.contains("zq%C3%A9") || address.contains("zq%25C3%25A9") || body.contains("{query}") || source.url.contains(QLatin1String("{")) == false) << source.id.toStdString() << ' ' << address.toStdString();
        EXPECT_FALSE(address.contains("{query}")) << source.id.toStdString();
        ++count;
    }
    EXPECT_GT(count, 900);
}

/// Each type of content and each subject has at least one source.
TEST_F(SearchTest, NothingIsLeftWithoutASource)
{
    for (const auto category : allCategories()) {
        SearchQuery query = words();
        query.categories = category;
        EXPECT_TRUE(std::ranges::any_of(services->sources().sources(), [&](const Source& source) { return source.accepts(query); })) << nameOf(category);
    }
    for (const auto& topic : allTopics()) {
        SearchQuery query = words();
        query.topic = topic;
        EXPECT_FALSE(services->sourcesFor(query).isEmpty()) << topic.toStdString();
    }
    for (const auto group : allGroups()) {
        EXPECT_TRUE(std::ranges::any_of(services->sources().sources(), [&](const Source& source) { return source.group == group; })) << nameOf(group);
    }
}

} // namespace
