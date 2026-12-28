/// Translation of the answers of the sources, and searches on the eD2k network.
#include "TestSupport.h"

using namespace ::testing;
using namespace mse;
using namespace mse::testing_support;
using namespace std::chrono_literals;

class ProviderTest : public Test
{
protected:
    ProviderTest()
    {
        context.query.text = QStringLiteral("jules verne");
    }

    /// Runs the provider of the source on one answer.
    Result<QList<SearchResult>> search(SourceKind kind, const QByteArray& body, const char* options = "{}")
    {
        context.source = makeSource("test", kind);
        context.source.options = json(options);
        http.answer("https://example.org/", body);
        return factory.create(kind)->search(context);
    }

    StubHttpClient http;
    Ed2kEngine ed2k{nullptr, http, [] { return Ed2kOptions{}; }, [](std::stop_token) { return QList<Ed2kServer>(); }, QString()};
    SiteSessions sessions{http};
    DefaultProviderFactory factory{sessions, ed2k};
    SearchContext context;
};

// ---- Address ------------------------------------------------------------------------------------------------

TEST_F(ProviderTest, ValuesOfTheAddressAreEncodedOnce)
{
    Source source = makeSource("x", SourceKind::Json, "https://a.org/{language}/?q={query}&n={limit}&c={category}&k={key}");
    source.options = json(R"({"categoryValues": {"audio": "a", "video": "v"}, "categoryDefault": "all",
                              "categoryJoin": "|", "languageDefault": "en"})");
    SearchQuery query;
    query.text = QStringLiteral("a&b=c {key} #é");
    query.limit = 7;
    EXPECT_EQ(buildUrl(source, query, {{}, QStringLiteral("s3cret")}).toString(QUrl::FullyEncoded),
              QStringLiteral("https://a.org/en/?q=a%26b%3Dc%20%7Bkey%7D%20%23%C3%A9&n=7&c=all&k=s3cret"));
    query.categories = Category::Audio | Category::Video | Category::Document;
    query.language = QStringLiteral("fr");
    EXPECT_TRUE(buildUrl(source, query, {}).toString(QUrl::FullyEncoded).contains(QLatin1String("/fr/")));
    EXPECT_TRUE(buildUrl(source, query, {}).toString(QUrl::FullyEncoded).contains(QLatin1String("c=a%7Cv")));
}

// ---- JSON ---------------------------------------------------------------------------------------------------

constexpr char kJsonOptions[] = R"({"items": "response.docs", "categoryMap": {"texts": "document"},
    "fields": {"title": "title", "url": "https://archive.org/details/{identifier}", "author": "creator", "date": "date",
               "size": "item_size", "formats": "format", "category": "mediatype", "seeders": "peers", "summary": "description"}})";

TEST_F(ProviderTest, JsonFieldsAreMapped)
{
    const auto results = search(SourceKind::Json, R"({"response": {"docs": [
        {"identifier": "a b", "title": "Vingt <b>mille</b> lieues &amp; plus", "creator": ["Jules Verne", "Hetzel"],
         "date": "1870-01-01T00:00:00Z", "item_size": 2048, "format": ["Text PDF", "EPUB", "Metadata", "VBR MP3"],
         "mediatype": "texts", "peers": 3, "description": ["one", "two"]},
        {"title": "No identifier"}]}})", kJsonOptions);
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 1); // An incomplete address is not displayed.
    const auto& result = results->first();
    EXPECT_EQ(result.title, QStringLiteral("Vingt mille lieues & plus"));
    EXPECT_EQ(result.url.toString(QUrl::FullyEncoded), QStringLiteral("https://archive.org/details/a%20b"));
    EXPECT_EQ(result.author, QStringLiteral("Jules Verne, Hetzel"));
    EXPECT_EQ(result.date.date(), QDate(1870, 1, 1));
    EXPECT_EQ(result.size, 2048);
    EXPECT_EQ(result.seeders, 3);
    EXPECT_EQ(result.formats, QStringList({QStringLiteral("pdf"), QStringLiteral("epub"), QStringLiteral("mp3")}));
    EXPECT_EQ(result.category, Category::Document);
    EXPECT_EQ(result.sourceId, QStringLiteral("test"));
}

TEST_F(ProviderTest, JsonErrorsAreReported)
{
    EXPECT_EQ(search(SourceKind::Json, "<html>blocked</html>").error().code, ErrorCode::Format);
    const auto refused = search(SourceKind::Json, R"({"error": {"info": "Too <i>busy</i>"}})");
    ASSERT_FALSE(refused);
    EXPECT_THAT(errorOf(refused), HasSubstr("Too busy"));
    EXPECT_TRUE(search(SourceKind::Json, "{}", kJsonOptions)->isEmpty());
}

TEST_F(ProviderTest, AStatusCanMeanThatNothingMatches)
{
    context.source = makeSource("test", SourceKind::Json);
    http.answer("https://example.org/", R"({"error": "not found"})", 404);
    EXPECT_EQ(factory.create(SourceKind::Json)->search(context).error().code, ErrorCode::Network);
    context.source.options = json(R"({"emptyStatus": 404})");
    const auto results = factory.create(SourceKind::Json)->search(context);
    ASSERT_TRUE(results);
    EXPECT_TRUE(results->isEmpty());
}

TEST_F(ProviderTest, AnOverloadedSiteIsAskedOnceAgain)
{
    NiceMock<MockHttpClient> site;
    SiteSessions siteSessions(site);
    DefaultProviderFactory local(siteSessions, ed2k);
    context.source = makeSource("test", SourceKind::Json);
    const auto busy = [](const char* delay) { return HttpResponse{429, {}, {{"retry-after", delay}}, {}}; };
    EXPECT_CALL(site, send).WillOnce(Return(busy("0"))).WillOnce(Return(HttpResponse{200, {}, {}, "[]"}));
    EXPECT_TRUE(local.create(SourceKind::Json)->search(context));
    Mock::VerifyAndClearExpectations(&site);
    EXPECT_CALL(site, send).Times(2).WillRepeatedly(Return(busy("0")));
    EXPECT_FALSE(local.create(SourceKind::Json)->search(context));
    Mock::VerifyAndClearExpectations(&site);
    EXPECT_CALL(site, send).WillOnce(Return(busy("3600"))); // Too long: the user sees the error.
    EXPECT_FALSE(local.create(SourceKind::Json)->search(context));
}

TEST_F(ProviderTest, DangerousLinksAreDropped)
{
    const auto results = search(SourceKind::Json, R"([{"t": "a", "u": "javascript:alert"}, {"t": "b", "u": "file:///etc/passwd"},
        {"t": "c", "u": "/relative"}, {"t": "", "u": "https://a.org"}, {"t": "d", "h": "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"}])",
        R"({"items": "", "fields": {"title": "t", "url": "u", "hash": "h"}})");
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 2);
    EXPECT_EQ(results->at(0).url, QUrl(QStringLiteral("https://example.org/relative")));
    EXPECT_EQ(results->at(1).url.scheme(), QStringLiteral("magnet"));
}

TEST_F(ProviderTest, TheLimitIsAppliedAndPositionsAreContinuous)
{
    context.query.limit = 2;
    const auto results = search(SourceKind::Json, R"([{"t": "", "u": "https://a.org/0"}, {"t": "1", "u": "https://a.org/1"},
        {"t": "2", "u": "https://a.org/2"}, {"t": "3", "u": "https://a.org/3"}])", R"({"fields": {"title": "t", "url": "u"}})");
    ASSERT_EQ(results->size(), 2);
    EXPECT_EQ(results->at(1).position, 1);
}

struct DateCase
{
    const char* name;
    const char* value;
    QDate expected;
};
class DateTest : public ProviderTest, public WithParamInterface<DateCase> {};

TEST_P(DateTest, IsUnderstood)
{
    const QByteArray body = QByteArray(R"([{"t": "x", "u": "https://a.org/", "d": )") + GetParam().value + "}]";
    const auto results = search(SourceKind::Json, body, R"({"fields": {"title": "t", "url": "u", "date": "d"}})");
    ASSERT_TRUE(results && results->size() == 1);
    EXPECT_EQ(results->first().date.date(), GetParam().expected);
}
INSTANTIATE_TEST_SUITE_P(All, DateTest,
                         Values(DateCase{"Year", "\"1870\"", {1870, 1, 1}}, DateCase{"YearNumber", "1870", {1870, 1, 1}},
                                DateCase{"Iso", "\"2024-02-29\"", {2024, 2, 29}},
                                DateCase{"Rfc2822", "\"Tue, 10 Jun 2025 12:00:00 +0000\"", {2025, 6, 10}},
                                DateCase{"Seconds", "1700000000", {2023, 11, 14}}, DateCase{"Text", "\"soon\"", {}},
                                DateCase{"Null", "null", {}}),
                         caseName<DateCase>);

// ---- Feeds --------------------------------------------------------------------------------------------------

TEST_F(ProviderTest, TorznabIsRead)
{
    const auto results = search(SourceKind::Feed, R"(<rss xmlns:torznab="http://torznab.com/schemas/2015/feed"><channel>
        <title>Indexer</title><item><title>Debian 12</title><link>https://example.org/t/1.torrent</link>
        <pubDate>Sat, 10 Jun 2023 12:00:00 +0000</pubDate><size>4096</size>
        <torznab:attr name="seeders" value="12"/><torznab:attr name="infohash" value="ABCDEFABCDEFABCDEFABCDEFABCDEFABCDEFABCD"/>
        </item></channel></rss>)");
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 1);
    EXPECT_EQ(results->first().seeders, 12);
    EXPECT_EQ(results->first().size, 4096);
    EXPECT_EQ(results->first().hash, QStringLiteral("abcdefabcdefabcdefabcdefabcdefabcdefabcd"));
    EXPECT_EQ(results->first().date.date(), QDate(2023, 6, 10));
}

TEST_F(ProviderTest, OpdsIsRead)
{
    const auto results = search(SourceKind::Feed, R"(<feed xmlns="http://www.w3.org/2005/Atom"><entry>
        <title>Le Tour du monde</title><author><name>Verne, Jules</name></author><published>2004-01-01T00:00:00+00:00</published>
        <link rel="alternate" href="/ebooks/800"/><summary>s</summary>
        <link rel="http://opds-spec.org/acquisition" type="application/epub+zip" href="/ebooks/800.epub"/></entry></feed>)");
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 1);
    EXPECT_EQ(results->first().url, QUrl(QStringLiteral("https://example.org/ebooks/800")));
    EXPECT_EQ(results->first().author, QStringLiteral("Verne, Jules"));
    EXPECT_EQ(results->first().formats, QStringList(QStringLiteral("epub")));
    EXPECT_EQ(results->first().category, Category::Document);
}

TEST_F(ProviderTest, FeedOptionsRewriteAndFilter)
{
    const auto results = search(SourceKind::Feed, R"(<rss><channel>
        <item><title>Jules Verne 1</title><link>https://example.org/ebooks/1.opds</link></item>
        <item><title>Jules Verne 2</title><link>https://example.org/authors/2</link></item>
        <item><title>Balzac</title><link>https://example.org/ebooks/3.opds</link></item></channel></rss>)",
        R"({"linkFilter": "/ebooks/", "linkPattern": "\\.opds$", "linkReplacement": "", "filterLocally": true})");
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 1);
    EXPECT_EQ(results->first().url, QUrl(QStringLiteral("https://example.org/ebooks/1")));
}

TEST_F(ProviderTest, FeedProblemsAreReported)
{
    EXPECT_THAT(errorOf(search(SourceKind::Feed, R"(<error code="100" description="Incorrect user credentials"/>)")),
                HasSubstr("Incorrect user credentials"));
    EXPECT_EQ(search(SourceKind::Feed, "<rss><item>").error().code, ErrorCode::Format);
    // Entities that grow exponentially must fail, not fill the memory.
    EXPECT_FALSE(search(SourceKind::Feed, R"(<!DOCTYPE x [<!ENTITY a "aaaaaaaaaa"><!ENTITY b "&a;&a;&a;&a;&a;&a;&a;&a;&a;&a;">
        <!ENTITY c "&b;&b;&b;&b;&b;&b;&b;&b;&b;&b;"><!ENTITY d "&c;&c;&c;&c;&c;&c;&c;&c;&c;&c;">]>
        <rss><item><title>&d;&d;&d;&d;</title></item></rss>)"));
}

// ---- HTML ---------------------------------------------------------------------------------------------------

constexpr char kHtmlOptions[] = R"({"item": "<li class=\"result\">.*?</li>", "title": "<h4>(.*?)</h4>", "link": "href=\"([^\"]+)\"",
    "summary": "<p>(.*?)</p>", "linkParameter": "redirect_url"})";

TEST_F(ProviderTest, HtmlResultsAreRead)
{
    const auto results = search(SourceKind::Html, R"(<li class="result"><h4> A <em>wiki</em></h4>
        <a href="/redirect?term=x&amp;redirect_url=http://wiki.onion/a%3Fb=1">go</a><p>text</p></li>
        <li class="result"><h4>Direct</h4><a href="https://b.org/">go</a></li>)", kHtmlOptions);
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 2);
    EXPECT_EQ(results->at(0).title, QStringLiteral("A wiki"));
    EXPECT_EQ(results->at(0).url, QUrl(QStringLiteral("http://wiki.onion/a?b=1")));
    EXPECT_EQ(results->at(0).summary, QStringLiteral("text"));
    EXPECT_EQ(results->at(1).url, QUrl(QStringLiteral("https://b.org/")));
    EXPECT_EQ(search(SourceKind::Html, "x", R"({"item": "("})").error().code, ErrorCode::Format);
}

TEST_F(ProviderTest, HtmlPagesGiveTheFileAndTheBaseOfTheirLinks)
{
    const auto results = search(SourceKind::Html, R"(<li class="result"><h4>App</h4><a href="apk/a">page</a><b>/repo/a.apk</b></li>)",
                                R"({"item": "<li.*?</li>", "title": "<h4>(.*?)</h4>", "link": "href=\"([^\"]+)\"",
                                    "file": "<b>(.*?)</b>", "baseUrl": "https://example.org/index/"})");
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 1);
    EXPECT_EQ(results->at(0).url, QUrl(QStringLiteral("https://example.org/index/apk/a")));
    EXPECT_EQ(results->at(0).file, QUrl(QStringLiteral("https://example.org/repo/a.apk")));
}

TEST_F(ProviderTest, HiddenFieldsOfTheFormAreCopied)
{
    context.source = makeSource("test", SourceKind::Html, "https://example.org/search?q={query}");
    context.source.options = json(kHtmlOptions);
    context.source.options[QStringLiteral("formUrl")] = QStringLiteral("https://example.org/");
    http.answer("https://example.org/", R"(<form><input type="hidden" name="token" value="a&amp;b"><input type="hidden" name="q" value="no"></form>)");
    ASSERT_TRUE(factory.create(SourceKind::Html)->search(context));
    ASSERT_EQ(http.state->requests.size(), 2);
    const QString url = http.state->requests[1].url.toString(QUrl::FullyEncoded);
    EXPECT_TRUE(url.contains(QLatin1String("token=a%26b"))) << url.toStdString();
    EXPECT_FALSE(url.contains(QLatin1String("q=no")));
    context.source.options[QStringLiteral("formUrl")] = QStringLiteral("https://evil.org/");
    EXPECT_EQ(factory.create(SourceKind::Html)->search(context).error().code, ErrorCode::Blocked);
}

TEST(PlainTextTest, TagsAndEntitiesAreRemoved)
{
    EXPECT_EQ(plainText(QStringLiteral("<p>a&nbsp;&lt;b&gt; &#233;&#x1F600; &unknown; &#0;</p>")),
              QString::fromUtf8("a <b> é😀 &unknown;"));
    EXPECT_EQ(plainText(QStringLiteral("&amp;lt;")), QStringLiteral("&lt;")); // Decoded once.
}

// ---- Request ------------------------------------------------------------------------------------------------

TEST_F(ProviderTest, TheRequestFollowsTheSource)
{
    context.source = makeSource("onion", SourceKind::Json, "http://juhanurmihxlp77nkq76byazcldy2hlmovfu2epvl5ankdibsot4csyd.onion/?q={query}");
    context.source.timeout = 45;
    EXPECT_FALSE(factory.create(SourceKind::Json)->search(context));
    EXPECT_TRUE(http.state->requests[0].viaTor);
    EXPECT_FALSE(http.state->requests[0].allowPrivate);
    EXPECT_EQ(http.state->requests[0].timeout, 45s);
}

TEST_F(ProviderTest, CredentialsAreUsedAsDeclared)
{
    context.source = makeSource("a");
    const auto send = [this](const char* auth) {
        context.source.auth = QLatin1String(auth);
        const auto done = factory.create(SourceKind::Json)->search(context);
        return done ? ErrorCode::Network : done.error().code;
    };
    EXPECT_EQ(send("basic"), ErrorCode::Auth); // Missing: nothing is sent.
    EXPECT_TRUE(http.state->requests.isEmpty());
    context.credentials = {QStringLiteral("bob"), QStringLiteral("pw")};
    send("basic");
    EXPECT_EQ(http.state->requests.last().user, QStringLiteral("bob"));
    send("bearer");
    EXPECT_EQ(http.state->requests.last().headers["Authorization"], "Bearer pw");
    EXPECT_TRUE(http.state->requests.last().user.isEmpty());
}

TEST_F(ProviderTest, ALinkNeedsNoRequest)
{
    context.source = makeSource("site", SourceKind::Link);
    const auto results = factory.create(SourceKind::Link)->search(context);
    ASSERT_TRUE(results && results->size() == 1);
    EXPECT_TRUE(results->first().opensSearch);
    EXPECT_EQ(results->first().url.toString(QUrl::FullyEncoded), QStringLiteral("https://example.org/?q=jules%20verne"));
    EXPECT_TRUE(http.state->requests.isEmpty());
}

TEST(JsonBody, TheWordsAreSentAsDataAndTheItemsAreFoundByName)
{
    StubHttpClient http;
    http.answer("https://example.org/", R"({"a": [{"video": {"id": "1", "title": {"runs": [{"text": "One "}, {"text": "video"}]}}}], "b": {"c": {"video": {"id": "2", "title": {"runs": [{"text": "Two"}]}}}}})");
    Source source = makeSource("s", SourceKind::Json, "https://example.org/search");
    source.options = json(R"({"body": {"q": "{query}", "n": "{limit}", "fixed": "x{query}", "list": ["{language}"]}, "itemsNamed": "video",
                              "fields": {"title": "title.runs", "url": "https://example.org/v/{id}"}})");
    SearchQuery query;
    query.text = QStringLiteral("a \"quote\" {limit}");
    query.limit = 7;
    SiteSessions sessions(http);
    const auto results = JsonProvider(sessions).search({source, query, {}, {}});
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 2);
    EXPECT_EQ(results->at(0).title, QStringLiteral("One video"));
    EXPECT_EQ(results->at(1).url, QUrl(QStringLiteral("https://example.org/v/2")));
    const auto request = http.state->requests.first();
    EXPECT_EQ(request.method, "POST");
    const auto body = QJsonDocument::fromJson(request.body).object();
    EXPECT_EQ(body[QStringLiteral("q")].toString(), query.text);
    EXPECT_EQ(body[QStringLiteral("n")].toInt(), 7);
    EXPECT_EQ(body[QStringLiteral("fixed")].toString(), QStringLiteral("x{query}"));
}
