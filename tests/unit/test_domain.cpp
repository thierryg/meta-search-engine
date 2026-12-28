/// Types, sources, addresses, settings and ranking: everything without input or output.
#include "TestSupport.h"

#include "core/AddressPolicy.h"
#include "core/ResultAggregator.h"

#include <QJsonArray>

using namespace ::testing;
using namespace mse;
using namespace mse::testing_support;

// ---- Types --------------------------------------------------------------------------------------------------

TEST(CategoryTest, IdentifiersAreReversible)
{
    EXPECT_EQ(allCategories().size(), 5);
    for (const auto category : allCategories()) {
        EXPECT_EQ(categoryFromId(categoryId(category)), category);
    }
    EXPECT_FALSE(categoryFromId(QStringLiteral("picture")));
}

TEST(CategoryTest, AnExtensionBelongsToOneCategory)
{
    QSet<QString> known;
    for (const auto category : allCategories()) {
        for (const auto& extension : extensionsOf(category)) {
            EXPECT_FALSE(known.contains(extension)) << extension.toStdString();
            known.insert(extension);
            EXPECT_EQ(categoryOfExtension(extension.toUpper()), category);
        }
    }
    EXPECT_FALSE(categoryOfExtension(QString()));
}

struct SizeCase
{
    const char* name;
    const char* text;
    qint64 expected;
};
class SizeTest : public TestWithParam<SizeCase> {};

TEST_P(SizeTest, IsParsed)
{
    EXPECT_EQ(parseSize(QString::fromUtf8(GetParam().text)), GetParam().expected);
}
INSTANTIATE_TEST_SUITE_P(All, SizeTest,
                         Values(SizeCase{"Bytes", "1024", 1024}, SizeCase{"Kilo", "1k", 1024},
                                SizeCase{"Mega", "700M", 734003200}, SizeCase{"MegaBytes", "700 MB", 734003200},
                                SizeCase{"Gibi", "1.5 GiB", 1610612736}, SizeCase{"Comma", "1,5 Go", 1610612736},
                                SizeCase{"Tera", "2T", 2199023255552}, SizeCase{"Spaces", "  5 m ", 5242880},
                                SizeCase{"Zero", "0", 0}, SizeCase{"Empty", "", -1}, SizeCase{"Negative", "-5M", -1},
                                SizeCase{"Word", "big", -1}, SizeCase{"UnknownUnit", "5 X", -1},
                                SizeCase{"TooLarge", "99999999999999999999T", -1}),
                         caseName<SizeCase>);

TEST(TypesTest, AnUnknownSizeHasNoText)
{
    EXPECT_EQ(formatSize(-1), QString());
    EXPECT_FALSE(formatSize(1536).isEmpty());
}

TEST(TypesTest, AQuerySurvivesTheStorage)
{
    SearchQuery query;
    query.text = QStringLiteral("jules verne – été");
    query.categories = Category::Document | Category::Audio;
    query.extensions = {QStringLiteral("pdf"), QStringLiteral("epub")};
    query.minSize = 10;
    query.maxSize = 5'000'000'000;
    query.after = QDate(2020, 2, 29);
    query.before = QDate(2026, 12, 27);
    query.language = QStringLiteral("fr");
    query.groups = {QStringLiteral("ebook"), QStringLiteral("web")};
    const auto copy = SearchQuery::fromJson(query.toJson());
    EXPECT_EQ(copy.toJson(), query.toJson());
    EXPECT_EQ(copy.categories, query.categories);
    EXPECT_EQ(copy.maxSize, 5'000'000'000);
    EXPECT_EQ(copy.after, query.after);
}

TEST(TypesTest, AMagnetLinkNeedsAValidHash)
{
    const QString hash(40, u'A');
    const auto link = magnetLink(hash, QStringLiteral("a & b"));
    EXPECT_TRUE(link.toString(QUrl::FullyEncoded).startsWith(QStringLiteral("magnet:?xt=urn:btih:") + hash.toLower()));
    EXPECT_TRUE(link.toString(QUrl::FullyEncoded).endsWith(QLatin1String("a%20%26%20b")));
    EXPECT_TRUE(magnetLink(QString(64, u'b'), {}).toString().contains(QLatin1String("urn:btmh:1220")));
    EXPECT_TRUE(magnetLink(QString(39, u'a'), {}).isEmpty());
    EXPECT_TRUE(magnetLink(QStringLiteral("%1&tr=evil").arg(hash.left(32)), {}).isEmpty());
}

// ---- Addresses ----------------------------------------------------------------------------------------------

struct AddressCase
{
    const char* name;
    const char* address;
    bool isPublic;
};
class AddressTest : public TestWithParam<AddressCase> {};

TEST_P(AddressTest, IsClassified)
{
    EXPECT_EQ(isPublicAddress(QString::fromLatin1(GetParam().address)), GetParam().isPublic);
}
INSTANTIATE_TEST_SUITE_P(
    All, AddressTest,
    Values(AddressCase{"Public4", "8.8.8.8", true}, AddressCase{"Public6", "2606:4700::1111", true},
           AddressCase{"Loopback4", "127.0.0.1", false}, AddressCase{"Loopback4Other", "127.8.9.1", false},
           AddressCase{"Loopback6", "::1", false}, AddressCase{"Any4", "0.0.0.0", false}, AddressCase{"Any6", "::", false},
           AddressCase{"Private10", "10.1.2.3", false}, AddressCase{"Private172", "172.31.255.255", false},
           AddressCase{"NotPrivate172", "172.32.0.1", true}, AddressCase{"Private192", "192.168.1.1", false},
           AddressCase{"SharedCgnat", "100.64.0.1", false}, AddressCase{"NotShared", "100.128.0.1", true},
           AddressCase{"CloudMetadata", "169.254.169.254", false}, AddressCase{"Documentation", "203.0.113.5", false},
           AddressCase{"Multicast", "224.0.0.1", false}, AddressCase{"Broadcast", "255.255.255.255", false},
           AddressCase{"LinkLocal6", "fe80::1", false}, AddressCase{"UniqueLocal6", "fd00::1", false},
           AddressCase{"Multicast6", "ff02::1", false}, AddressCase{"Mapped4", "::ffff:127.0.0.1", false},
           AddressCase{"MappedPublic4", "::ffff:8.8.8.8", true}, AddressCase{"Nat64Private", "64:ff9b::10.0.0.1", false},
           AddressCase{"SixToFourPrivate", "2002:c0a8:0101::1", false}, AddressCase{"Teredo", "2001:0:1::1", false},
           AddressCase{"Documentation6", "2001:db8::1", false}, AddressCase{"Text", "localhost", false},
           AddressCase{"Empty", "", false}),
    caseName<AddressCase>);

TEST(OnionTest, TheChecksumIsVerified)
{
    const QString address = QLatin1String(kOnion);
    EXPECT_TRUE(isValidOnionHost(address));
    EXPECT_TRUE(isValidOnionHost(address.toUpper()));
    EXPECT_TRUE(isValidOnionHost(QStringLiteral("www.") + address));
    QString typo = address;
    typo[3] = typo[3] == u'a' ? u'b' : u'a';
    EXPECT_FALSE(isValidOnionHost(typo));
    EXPECT_FALSE(isValidOnionHost(QStringLiteral("expyuzz4wqqyqhjn.onion"))); // Version 2, abandoned.
    EXPECT_FALSE(isValidOnionHost(QStringLiteral("example.org")));
    EXPECT_FALSE(isValidOnionHost(QString(56, u'!') + QStringLiteral(".onion")));
}

// ---- Sources ------------------------------------------------------------------------------------------------

struct SourceCase
{
    const char* name;
    std::function<void(Source&)> change;
    const char* error; ///< Null when the source must stay valid.
};
class SourceValidationTest : public TestWithParam<SourceCase> {};

TEST_P(SourceValidationTest, IsVerified)
{
    Source source = makeSource("test");
    source.origin = SourceOrigin::Synchronized;
    GetParam().change(source);
    const auto valid = validateSource(source);
    EXPECT_EQ(errorOf(valid), GetParam().error ? GetParam().error : "success");
}
INSTANTIATE_TEST_SUITE_P(
    All, SourceValidationTest,
    Values(SourceCase{"Valid", [](Source&) {}, nullptr},
           SourceCase{"IdentifierWithSlash", [](Source& s) { s.id = QStringLiteral("../x"); }, "invalid identifier"},
           SourceCase{"NoName", [](Source& s) { s.name.clear(); }, "missing name"},
           SourceCase{"Priority", [](Source& s) { s.priority = 0; }, "priority or timeout out of range"},
           SourceCase{"Timeout", [](Source& s) { s.timeout = 999; }, "priority or timeout out of range"},
           SourceCase{"Auth", [](Source& s) { s.auth = QStringLiteral("magic"); }, "unknown authentication"},
           SourceCase{"NoTls", [](Source& s) { s.url = QStringLiteral("http://example.org/?q={query}"); }, "the address must use https"},
           SourceCase{"LinkWithoutTls", [](Source& s) { s.kind = SourceKind::Link; s.url = QStringLiteral("http://example.org/"); }, nullptr},
           SourceCase{"File", [](Source& s) { s.url = QStringLiteral("file:///etc/passwd"); }, "invalid address"},
           SourceCase{"Script", [](Source& s) { s.kind = SourceKind::Link; s.url = QStringLiteral("javascript://x/alert"); }, "the address must use https"},
           SourceCase{"HostFromQuery", [](Source& s) { s.url = QStringLiteral("https://{query}.example.org/"); }, "placeholders are not allowed in the host name"},
           SourceCase{"UserInAddress", [](Source& s) { s.url = QStringLiteral("https://user@example.org/"); }, "placeholders are not allowed in the host name"},
           SourceCase{"LocalFromCatalog", [](Source& s) { s.options[QStringLiteral("local")] = true; }, "a downloaded catalog cannot use the local network"},
           SourceCase{"LocalFromUser", [](Source& s) { s.options[QStringLiteral("local")] = true; s.origin = SourceOrigin::User; s.url = QStringLiteral("http://127.0.0.1:8080/"); }, nullptr},
           SourceCase{"PeersFromCatalog", [](Source& s) { s.kind = SourceKind::Ed2k; }, "a downloaded catalog cannot use a peer-to-peer network"},
           SourceCase{"Onion", [](Source& s) { s.url = QStringLiteral("http://%1/?q={query}").arg(QLatin1String(kOnion)); }, nullptr},
           SourceCase{"WrongOnion", [](Source& s) { s.url = QStringLiteral("http://%1.onion/").arg(QString(56, u'a')); }, "invalid onion address (wrong checksum)"}),
    caseName<SourceCase>);

TEST(TopicTest, UnknownSubjectsAreIgnored)
{
    Source source = makeSource("a", SourceKind::Link, "https://example.org/?q={query}");
    source.topic = QStringLiteral("medicine");
    QJsonObject object = source.toJson();
    const auto topicOf = [&object] {
        const QJsonObject catalog{{QStringLiteral("format"), 1}, {QStringLiteral("sources"), QJsonArray{object}}};
        const auto read = parseCatalog(QJsonDocument(catalog).toJson(), SourceOrigin::User);
        return read && read->size() == 1 ? read->first().topic : QStringLiteral("not read");
    };
    EXPECT_EQ(topicOf(), QStringLiteral("medicine"));
    object[QStringLiteral("topic")] = QStringLiteral("alchemy");
    EXPECT_EQ(topicOf(), QString());
    SearchQuery query;
    query.topic = QStringLiteral("law");
    EXPECT_EQ(SearchQuery::fromJson(query.toJson()).topic, query.topic);
}

TEST(SourceTest, FiltersByCategoryAndLanguage)
{
    Source source = makeSource("test");
    SearchQuery query;
    query.categories = Category::Audio;
    query.language = QStringLiteral("fr");
    EXPECT_TRUE(source.accepts(query)); // Nothing declared: it may contain everything.
    source.categories = Category::Video;
    EXPECT_FALSE(source.accepts(query));
    source.categories = Category::Video | Category::Audio;
    source.languages = {QStringLiteral("de")};
    EXPECT_FALSE(source.accepts(query));
    source.languages.append(QStringLiteral("fr"));
    EXPECT_TRUE(source.accepts(query));
}

TEST(CatalogTest, AnInvalidEntryDoesNotHideTheOthers)
{
    QStringList warnings;
    const auto sources = parseCatalog(R"({"format": 1, "sources": [
        {"id": "a", "name": "A", "group": "web", "kind": "link", "url": "https://a.org/"},
        {"id": "a", "name": "Again", "group": "web", "kind": "link", "url": "https://b.org/"},
        {"id": "b", "name": "B", "group": "moon", "kind": "link", "url": "https://b.org/"},
        {"id": "c", "name": "C", "group": "web", "kind": "magic", "url": "https://b.org/"},
        {"id": "d", "name": "D", "group": "web", "kind": "link", "url": "https://b.org/", "categories": ["x"]},
        42]})", SourceOrigin::Synchronized, &warnings);
    ASSERT_TRUE(sources) << errorOf(sources);
    ASSERT_EQ(sources->size(), 1);
    EXPECT_EQ(sources->first().rights, QStringLiteral("unverified")); // Pessimistic default.
    EXPECT_EQ(warnings.size(), 5);
}

TEST(CatalogTest, RefusesOtherDocuments)
{
    for (const char* text : {"", "<html>", "[]", "{}", R"({"format": 2, "sources": []})", R"({"format": 1, "sources": {}})"}) {
        EXPECT_FALSE(parseCatalog(text, SourceOrigin::User)) << text;
    }
}

TEST(CatalogTest, ASourceSurvivesTheStorage)
{
    Source source = makeSource("full", SourceKind::Feed);
    source.description = QStringLiteral("d");
    source.homepage = QStringLiteral("https://example.org/");
    source.categories = Category::Document;
    source.languages = {QStringLiteral("fr")};
    source.verified = QDate(2026, 12, 27);
    source.auth = QStringLiteral("basic");
    source.options = json(R"({"filterLocally": true})");
    source.enabled = false;
    const auto copy = parseCatalog(writeCatalog({source}), SourceOrigin::User);
    ASSERT_TRUE(copy && copy->size() == 1);
    EXPECT_EQ(copy->first().toJson(), source.toJson());
}

// ---- Shipped catalogs ---------------------------------------------------------------------------------------

class ShippedCatalogTest : public TestWithParam<const char*>
{
protected:
    static QList<Source> read(const char* name, QStringList* warnings = nullptr)
    {
        QFile file(QStringLiteral(MSE_SOURCE_DIR "/data/catalog/") + QLatin1String(name));
        EXPECT_TRUE(file.open(QIODevice::ReadOnly));
        return parseCatalog(file.readAll(), SourceOrigin::Builtin, warnings).value_or(QList<Source>());
    }
};

TEST_P(ShippedCatalogTest, EveryEntryIsUsable)
{
    QStringList warnings;
    const auto sources = read(GetParam(), &warnings);
    EXPECT_GT(sources.size(), 50);
    EXPECT_EQ(warnings, QStringList());
    static const QStringList rights{QStringLiteral("open"), QStringLiteral("mixed"), QStringLiteral("unverified")};
    static const QStringList patterns{QStringLiteral("item"), QStringLiteral("title"), QStringLiteral("link"), QStringLiteral("summary"),
                                      QStringLiteral("linkPattern"), QStringLiteral("linkFilter")};
    for (const auto& source : sources) {
        SCOPED_TRACE(source.id.toStdString());
        EXPECT_TRUE(rights.contains(source.rights));
        for (const auto& name : patterns) {
            EXPECT_TRUE(QRegularExpression(source.options[name].toString()).isValid()) << name.toStdString();
        }
        if (source.kind == SourceKind::Json) {
            EXPECT_FALSE(source.options[QStringLiteral("fields")][QStringLiteral("title")].toString().isEmpty());
        }
        if (source.kind == SourceKind::Html) {
            EXPECT_FALSE(source.options[QStringLiteral("item")].toString().isEmpty());
        }
        if (source.kind == SourceKind::Link) { // The whole address must be understood.
            SearchQuery query;
            query.text = QStringLiteral("a b&c");
            EXPECT_FALSE(buildUrl(source, query, {}).toString(QUrl::FullyEncoded).contains(QLatin1String("%7B")));
        }
    }
}
INSTANTIATE_TEST_SUITE_P(All, ShippedCatalogTest, Values("sources.json", "search-engines.json"),
                         [](const auto& item) { return item.index == 0 ? "Sources" : "SearchEngines"; });

// ---- Settings -----------------------------------------------------------------------------------------------

TEST(SettingsTest, EveryDescriptionIsConsistent)
{
    const auto defaults = Settings::defaults();
    QSet<QString> keys;
    for (const auto& descriptor : settingDescriptors()) {
        SCOPED_TRACE(descriptor.key);
        EXPECT_FALSE(keys.contains(QLatin1String(descriptor.key)));
        keys.insert(QLatin1String(descriptor.key));
        EXPECT_STRNE(descriptor.label, "");
        Settings copy = defaults;
        const auto written = writeSetting(copy, descriptor, readSetting(defaults, descriptor));
        EXPECT_TRUE(written) << errorOf(written); // The default value is acceptable.
        EXPECT_FALSE(writeSetting(copy, descriptor, QJsonValue::Null)); // No type is null.
        EXPECT_EQ(findSetting(QLatin1String(descriptor.key)), &descriptor);
    }
    EXPECT_GT(keys.size(), 50);
    EXPECT_EQ(findSetting(QStringLiteral("nothing")), nullptr);
}

TEST(SettingsTest, EnglishIsTheDefaultLanguage)
{
    EXPECT_EQ(Settings::defaults().language, QStringLiteral("en"));
    EXPECT_EQ(findSetting(QStringLiteral("language"))->choices.size(), 12);
}

TEST(SettingsTest, InvalidValuesAreRefused)
{
    Settings settings = Settings::defaults();
    const auto write = [&settings](const char* key, const QJsonValue& value) {
        return writeSetting(settings, *findSetting(QLatin1String(key)), value).has_value();
    };
    EXPECT_FALSE(write("torrentSeedPercent", -1));
    EXPECT_FALSE(write("torrentSeedPercent", 65536));
    EXPECT_FALSE(write("torrentSeedPercent", QStringLiteral("9050")));
    EXPECT_FALSE(write("theme", QStringLiteral("pink")));
    EXPECT_FALSE(write("torEnabled", 1));
    EXPECT_FALSE(write("downloadFolder", QStringLiteral("relative/folder")));
    EXPECT_TRUE(write("downloadFolder", QString()));
    EXPECT_TRUE(write("downloadFolder", QStringLiteral("/srv/files")));
    EXPECT_TRUE(write("excludedWords", QJsonArray{QStringLiteral(" cam "), QString(), QStringLiteral("trailer")}));
    EXPECT_EQ(settings.excludedWords, QStringList({QStringLiteral("cam"), QStringLiteral("trailer")}));
    EXPECT_EQ(settings.torrentSeedPercent, 100);
}

TEST(SettingsTest, AWrongFileKeepsTheOtherValues)
{
    const auto settings = Settings::fromJson(json(R"({"theme": "dark", "textSize": 5000, "torrentSeedPercent": "x", "unknown": 1})"));
    EXPECT_EQ(settings.theme, QStringLiteral("dark"));
    EXPECT_EQ(settings.textSize, 100);
    EXPECT_EQ(settings.torrentSeedPercent, 100);
}

TEST(SettingsTest, EverythingSurvivesTheStorage)
{
    const QTemporaryDir directory;
    Settings settings = Settings::defaults();
    settings.downloadFolder = QStringLiteral("/srv/done");
    settings.incompleteFolder = QStringLiteral("/srv/progress");
    settings.fileManager = QStringLiteral("nemo");
    settings.serverLists = {{QStringLiteral("A"), QStringLiteral("https://a.org/server.met"), false, QStringLiteral("note")}};
    settings.lastSync = QDateTime(QDate(2026, 12, 27), QTime(10, 0));
    ASSERT_TRUE(settings.save(directory.path()));
    const auto copy = Settings::load(directory.path());
    EXPECT_EQ(copy.toJson(), settings.toJson());
    EXPECT_EQ(copy.serverLists, settings.serverLists);
    EXPECT_EQ(Settings::load(QStringLiteral("/nonexistent")).toJson(), Settings::defaults().toJson());
}

TEST(SettingsTest, TheServerListsOfTheUserAreShipped)
{
    const auto lists = defaultServerLists();
    QStringList addresses;
    int enabled = 0;
    for (const auto& list : lists) {
        addresses.append(list.url);
        enabled += list.enabled;
        EXPECT_TRUE(list.enabled || !list.note.isEmpty()) << list.name.toStdString(); // A disabled list says why.
    }
    EXPECT_GE(enabled, 5);
    for (const char* host : {"emule-security.org", "electronika.fr", "2z4u.de", "emule-inside.net", "gruk.org", "emule-qt.org"}) {
        EXPECT_FALSE(addresses.filter(QLatin1String(host)).isEmpty()) << host;
    }
}

// ---- Ranking ------------------------------------------------------------------------------------------------

struct IdentityCase
{
    const char* name;
    const char* a;
    const char* b;
    bool same;
};
class IdentityTest : public TestWithParam<IdentityCase> {};

TEST_P(IdentityTest, IsComputed)
{
    const auto a = ResultAggregator::identity(makeResult("a", GetParam().a));
    const auto b = ResultAggregator::identity(makeResult("b", GetParam().b));
    EXPECT_EQ(a == b, GetParam().same) << a.toStdString() << " / " << b.toStdString();
}
INSTANTIATE_TEST_SUITE_P(
    All, IdentityTest,
    Values(IdentityCase{"Scheme", "http://a.org/x", "https://a.org/x", true}, IdentityCase{"Www", "https://www.a.org/x", "https://a.org/x", true},
           IdentityCase{"Slash", "https://a.org/x/", "https://a.org/x", true}, IdentityCase{"Case", "https://A.org/x", "https://a.org/x", true},
           IdentityCase{"Tracking", "https://a.org/x?utm_source=b", "https://a.org/x", true},
           IdentityCase{"Query", "https://a.org/x?id=1", "https://a.org/x?id=2", false},
           IdentityCase{"Path", "https://a.org/X", "https://a.org/x", false},
           IdentityCase{"Host", "https://a.org/x", "https://b.org/x", false},
           IdentityCase{"Magnet", "magnet:?xt=urn:btih:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA&dn=1",
                        "magnet:?xt=urn:btih:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa&dn=2", true}),
    caseName<IdentityCase>);

class RankingTest : public Test
{
protected:
    static QStringList titles(const QList<SearchResult>& results)
    {
        QStringList list;
        for (const auto& result : results) {
            list.append(result.title);
        }
        return list;
    }
    SearchQuery query;
    RankingOptions options;
};

TEST_F(RankingTest, AnItemFoundTwiceComesFirst)
{
    query.text = QStringLiteral("linux");
    ResultAggregator aggregator(query, options);
    auto first = makeResult("one", "https://a.org/1", "a");
    auto second = makeResult("two", "https://a.org/2", "a");
    second.position = 1;
    auto again = makeResult("two", "https://www.a.org/2/", "b");
    again.size = 42;
    aggregator.add({first, second}, 50);
    aggregator.add({again}, 50);
    const auto results = aggregator.ranked();
    ASSERT_EQ(titles(results), QStringList({QStringLiteral("two"), QStringLiteral("one")}));
    EXPECT_EQ(results[0].alsoIn, QStringList(QStringLiteral("b")));
    EXPECT_EQ(results[0].size, 42); // Completed by the second source.
}

TEST_F(RankingTest, ThePriorityAndTheTitleMatter)
{
    query.text = QStringLiteral("Jules Verne");
    ResultAggregator aggregator(query, options);
    aggregator.add({makeResult("other", "https://a.org/1", "a")}, 60);
    aggregator.add({makeResult("low", "https://b.org/1", "b")}, 10);
    aggregator.add({makeResult("jules VERNE", "https://c.org/1", "c")}, 50);
    EXPECT_EQ(titles(aggregator.ranked()), QStringList({QStringLiteral("jules VERNE"), QStringLiteral("other"), QStringLiteral("low")}));
}

TEST_F(RankingTest, OneSiteDoesNotConfirmItself)
{
    const auto scoreOf = [this](const char* firstSite, const char* secondSite) {
        ResultAggregator aggregator(query, options);
        auto first = makeResult("item", "https://a.org/1", "a");
        auto second = makeResult("item", "https://a.org/1", "b");
        first.site = QLatin1String(firstSite);
        second.site = QLatin1String(secondSite);
        aggregator.add({first}, 50);
        aggregator.add({second}, 50);
        return aggregator.ranked().constFirst().score;
    };
    EXPECT_DOUBLE_EQ(scoreOf("a.org", "b.org"), 2 * scoreOf("a.org", "a.org"));
}

TEST_F(RankingTest, TheAuthorCompletesTheTitle)
{
    query.text = QStringLiteral("jules verne");
    ResultAggregator aggregator(query, options);
    auto byAuthor = makeResult("The Mysterious Island", "https://b.org/1", "b");
    byAuthor.author = QStringLiteral("Verne, Jules");
    aggregator.add({makeResult("Another island", "https://a.org/1", "a")}, 50);
    aggregator.add({byAuthor}, 50);
    EXPECT_EQ(aggregator.ranked().constFirst().author, byAuthor.author);
}

TEST_F(RankingTest, TheMergeIsOptional)
{
    options.merge = false;
    ResultAggregator aggregator(query, options);
    aggregator.add({makeResult("x", "https://a.org/1", "a"), makeResult("x", "https://a.org/1", "a")}, 50);
    aggregator.add({makeResult("x", "https://a.org/1", "b")}, 50);
    EXPECT_EQ(aggregator.ranked().size(), 2); // A source never repeats itself.
}

TEST_F(RankingTest, EveryOrderIsSupportedAndLinksComeLast)
{
    auto a = makeResult("a", "https://a.org/a");
    a.size = 1;
    a.seeders = 9;
    a.date = QDateTime(QDate(2020, 1, 1), {});
    auto b = makeResult("b", "https://a.org/b");
    b.size = 2;
    b.date = QDateTime(QDate(2024, 1, 1), {});
    auto c = makeResult("c", "https://a.org/c");
    c.position = 1;
    auto link = makeResult("link", "https://b.org/");
    link.opensSearch = true;
    const auto order = [&](const char* sortBy) {
        options.sortBy = QLatin1String(sortBy);
        ResultAggregator aggregator(query, options);
        aggregator.add({link, c, a, b}, 50);
        return titles(aggregator.ranked()).join(QString());
    };
    EXPECT_EQ(order("size"), QStringLiteral("baclink"));
    EXPECT_EQ(order("date"), QStringLiteral("baclink"));
    EXPECT_EQ(order("seeders"), QStringLiteral("abclink"));
}

struct FilterCase
{
    const char* name;
    std::function<void(SearchQuery&, RankingOptions&, SearchResult&)> change;
    bool accepted;
    bool acceptedWhenStrict;
};
class FilterTest : public TestWithParam<FilterCase> {};

TEST_P(FilterTest, IsApplied)
{
    SearchQuery query;
    RankingOptions options;
    auto result = makeResult("Title", "https://a.org/page");
    GetParam().change(query, options, result);
    EXPECT_EQ(ResultAggregator::accepts(result, query, options), GetParam().accepted);
    options.strict = true;
    EXPECT_EQ(ResultAggregator::accepts(result, query, options), GetParam().acceptedWhenStrict);
}
INSTANTIATE_TEST_SUITE_P(
    All, FilterTest,
    Values(FilterCase{"Nothing", [](auto&, auto&, auto&) {}, true, true},
           FilterCase{"UnknownSize", [](auto& q, auto&, auto&) { q.minSize = 1; }, true, false},
           FilterCase{"TooSmall", [](auto& q, auto&, auto& r) { q.minSize = 10; r.size = 9; }, false, false},
           FilterCase{"ExactSize", [](auto& q, auto&, auto& r) { q.minSize = q.maxSize = r.size = 10; }, true, true},
           FilterCase{"TooLarge", [](auto& q, auto&, auto& r) { q.maxSize = 10; r.size = 11; }, false, false},
           FilterCase{"UnknownCategory", [](auto& q, auto&, auto&) { q.categories = Category::Audio; }, true, false},
           FilterCase{"OtherCategory", [](auto& q, auto&, auto& r) { q.categories = Category::Audio; r.category = Category::Video; }, false, false},
           FilterCase{"SameCategory", [](auto& q, auto&, auto& r) { q.categories = Category::Audio; r.category = Category::Audio; }, true, true},
           FilterCase{"UnknownDate", [](auto& q, auto&, auto&) { q.after = QDate(2020, 1, 1); }, true, false},
           FilterCase{"TooOld", [](auto& q, auto&, auto& r) { q.after = QDate(2020, 1, 1); r.date = QDate(2019, 12, 31).startOfDay(); }, false, false},
           FilterCase{"TooRecent", [](auto& q, auto&, auto& r) { q.before = QDate(2020, 1, 1); r.date = QDate(2020, 1, 2).startOfDay(); }, false, false},
           FilterCase{"LastDay", [](auto& q, auto&, auto& r) { q.before = QDate(2020, 1, 1); r.date = QDate(2020, 1, 1).startOfDay(); }, true, true},
           FilterCase{"FormatInAddress", [](auto& q, auto&, auto& r) { q.extensions = {QStringLiteral("pdf")}; r.url = QUrl(QStringLiteral("https://a.org/x.PDF")); }, true, true},
           FilterCase{"OtherFormat", [](auto& q, auto&, auto& r) { q.extensions = {QStringLiteral("pdf")}; r.formats = {QStringLiteral("epub")}; }, false, false},
           FilterCase{"PageIsNotAFormat", [](auto& q, auto&, auto& r) { q.extensions = {QStringLiteral("pdf")}; r.url = QUrl(QStringLiteral("https://a.org/x.php")); }, true, false},
           FilterCase{"ExcludedWord", [](auto&, auto& o, auto&) { o.excludedWords = {QStringLiteral("titl")}; }, false, false},
           FilterCase{"FewPeers", [](auto&, auto& o, auto& r) { o.minSeeders = 5; r.seeders = 4; }, false, false},
           FilterCase{"NotATorrent", [](auto&, auto& o, auto&) { o.minSeeders = 5; }, true, true},
           FilterCase{"LinkToAWebsite", [](auto& q, auto&, auto& r) { q.minSize = 10; r.opensSearch = true; }, true, true}),
    caseName<FilterCase>);

TEST(ResultAggregator, AMergedResultKeepsWhatEachSourceKnows)
{
    SearchResult poor = makeResult("book", "https://example.org/book", "a");
    SearchResult rich = makeResult("book", "https://example.org/book", "b");
    rich.author = QStringLiteral("Jules Verne");
    rich.formats = {QStringLiteral("EPUB")};
    rich.category = Category::Document;
    for (const bool first : {true, false}) { // The order of the answers changes nothing.
        ResultAggregator aggregator(SearchQuery{}, RankingOptions{});
        aggregator.add({first ? rich : poor}, 50);
        aggregator.add({first ? poor : rich}, 50);
        const auto merged = aggregator.ranked();
        ASSERT_EQ(merged.size(), 1);
        EXPECT_EQ(merged[0].author, rich.author);
        EXPECT_EQ(merged[0].formats, rich.formats);
        EXPECT_EQ(merged[0].category, rich.category);
    }
}
