/// @file test_agents.cpp
/// AI agents: programming interfaces, Model Context Protocol, usage and connection states.
#include "TestSupport.h"

#include "core/AgentMonitor.h"
#include "core/AgentProvider.h"
#include "core/McpClient.h"
#include "core/McpServer.h"

#include <QJsonArray>

using namespace mse;
using namespace mse::testing_support;
using namespace ::testing;

namespace {

Source makeAgent(const char* protocol, const char* url = "https://agent.example.org")
{
    Source agent = makeSource("agent-test", SourceKind::Agent, url);
    agent.group = SourceGroup::Ai;
    agent.auth = QStringLiteral("bearer");
    agent.options = {{QStringLiteral("protocol"), QLatin1String(protocol)}, {QStringLiteral("model"), QStringLiteral("test-model")}};
    return agent;
}

const Credentials kKey{{}, QStringLiteral("s3cret")};

QJsonObject bodyOf(const HttpRequest& request)
{
    return QJsonDocument::fromJson(request.body).object();
}

// ---- Programming interfaces ---------------------------------------------------------------------------------

struct ProtocolCase
{
    const char* name;
    const char* path;
    const char* header; ///< Contains the key.
    const char* tool;   ///< Web search in the body.
    const char* answer; ///< Cites https://pages.example.org/a.
    qint64 input, output;
};
void PrintTo(const ProtocolCase& item, std::ostream* stream) { *stream << item.name; }

class ProtocolTest : public TestWithParam<ProtocolCase>
{
protected:
    StubHttpClient http;
};

TEST_P(ProtocolTest, ASearchReturnsTheCitedPages)
{
    const auto& item = GetParam();
    http.answer("https://agent.example.org/", item.answer);
    ModelRequest request;
    request.system = QStringLiteral("rules");
    request.user = QStringLiteral("jules verne");
    request.webSearch = true;
    const auto answer = AgentClient(http).ask(makeAgent(item.name), kKey, request);
    ASSERT_TRUE(answer) << errorOf(answer);
    ASSERT_FALSE(answer->citations.isEmpty());
    EXPECT_EQ(answer->citations.first().url, QUrl(QStringLiteral("https://pages.example.org/a")));
    EXPECT_EQ(answer->citations.first().title, QStringLiteral("Page A"));
    EXPECT_EQ(answer->inputTokens, item.input);
    EXPECT_EQ(answer->outputTokens, item.output);
    ASSERT_EQ(http.state->requests.size(), 1);
    const auto& sent = http.state->requests.first();
    EXPECT_EQ(sent.method, "POST");
    EXPECT_EQ(sent.url.path(), QLatin1String(item.path));
    EXPECT_TRUE(sent.headers.value(item.header).endsWith("s3cret"));
    EXPECT_FALSE(sent.url.toString().contains(QLatin1String("s3cret"))); // The logs of the servers keep the addresses.
    EXPECT_FALSE(sent.redirects); // Another server must not receive the key.
    EXPECT_TRUE(sent.body.contains("jules verne"));
    EXPECT_TRUE(sent.body.contains(item.tool)) << sent.body.toStdString();
}

TEST_P(ProtocolTest, AnErrorIsExplained)
{
    http.answer("https://agent.example.org/", R"({"error": {"message": "wrong key"}})", 401);
    const auto answer = AgentClient(http).ask(makeAgent(GetParam().name), kKey, {});
    ASSERT_FALSE(answer);
    EXPECT_EQ(answer.error().code, ErrorCode::Auth);
    EXPECT_TRUE(answer.error().message.contains(QLatin1String("wrong key")));
    EXPECT_FALSE(answer.error().message.contains(QLatin1String("s3cret")));
}

TEST_P(ProtocolTest, AStrangeAnswerNeverCrashes)
{
    for (const char* body : {"", "null", "[]", "{}", "<html>", R"({"content": 3, "output": {}, "steps": [1], "outputs": "x", "results": null, "choices": []})"}) {
        http.answer("https://agent.example.org/", body);
        const auto answer = AgentClient(http).ask(makeAgent(GetParam().name), kKey, {});
        EXPECT_TRUE(!answer || answer->citations.isEmpty()) << body;
    }
}

INSTANTIATE_TEST_SUITE_P(All, ProtocolTest, Values(
    ProtocolCase{"claude", "/v1/messages", "x-api-key", "web_search_20260318",
        R"({"stop_reason": "end_turn", "usage": {"input_tokens": 12, "output_tokens": 7}, "content": [
            {"type": "web_search_tool_result", "content": [{"url": "https://pages.example.org/b", "title": "Page B", "page_age": "2025-01-02"}]},
            {"type": "text", "text": "Found", "citations": [{"url": "https://pages.example.org/a", "title": "Page A", "cited_text": "An extract"}]}]})", 12, 7},
    ProtocolCase{"responses", "/v1/responses", "Authorization", "web_search",
        R"({"usage": {"input_tokens": 3, "output_tokens": 4}, "output": [{"type": "web_search_call"}, {"type": "message", "content": [
            {"type": "output_text", "text": "Page A: a novel", "annotations": [{"type": "url_citation", "url": "https://pages.example.org/a", "title": "Page A", "start_index": 2}]}]}]})", 3, 4},
    ProtocolCase{"gemini", "/v1beta/interactions", "x-goog-api-key", "google_search",
        R"({"usage": {"total_input_tokens": 5, "total_output_tokens": 6}, "steps": [{"type": "model_output", "content": [
            {"type": "text", "text": "Page A", "annotations": [{"type": "url_citation", "url": "https://pages.example.org/a", "title": "Page A"}]}]}]})", 5, 6},
    ProtocolCase{"mistral", "/v1/conversations", "Authorization", "web_search",
        R"({"usage": {"prompt_tokens": 8, "completion_tokens": 9}, "outputs": [{"type": "tool.execution"}, {"type": "message.output", "content": [
            {"type": "text", "text": "Page A"}, {"type": "tool_reference", "url": "https://pages.example.org/a", "title": "Page A"}]}]})", 8, 9},
    ProtocolCase{"perplexity", "/search", "Authorization", "max_results",
        R"({"results": [{"url": "https://pages.example.org/a", "title": "Page A", "snippet": "An extract", "date": "2025-02-03"}]})", 0, 0}),
    caseName<ProtocolCase>);

class AgentTest : public DirectoryTest
{
protected:
    /// Results of the agent as a source of the search.
    Result<QList<SearchResult>> search(const Source& agent, const SearchQuery& query = words("jules verne"), int limit = 0)
    {
        ledger = std::make_unique<AgentLedger>(at(QStringLiteral("usage.json")));
        const AgentAccess access{*ledger, [limit] { return limit; }};
        return AgentProvider(http, access).search({agent, query, kKey, {}});
    }
    static SearchQuery words(const char* text)
    {
        SearchQuery query;
        query.text = QString::fromUtf8(text);
        return query;
    }

    StubHttpClient http;
    std::unique_ptr<AgentLedger> ledger;
};

TEST_F(AgentTest, ClaudeContinuesAfterAPause)
{
    MockHttpClient client;
    const auto reply = [](const char* body) { return HttpResponse{200, {}, {}, body}; };
    HttpRequest second;
    EXPECT_CALL(client, send).WillOnce(Return(reply(R"({"stop_reason": "pause_turn", "content": [{"type": "text", "text": "One "}], "usage": {"input_tokens": 1}})")))
        .WillOnce(DoAll(SaveArg<0>(&second), Return(reply(R"({"stop_reason": "end_turn", "content": [{"type": "text", "text": "two"}], "usage": {"input_tokens": 2}})"))));
    const auto answer = AgentClient(client).ask(makeAgent("claude"), kKey, {});
    ASSERT_TRUE(answer);
    EXPECT_EQ(answer->text, QStringLiteral("One two"));
    EXPECT_EQ(answer->inputTokens, 3);
    EXPECT_EQ(bodyOf(second)[QStringLiteral("messages")].toArray().size(), 2);
}

TEST_F(AgentTest, APauseWithoutEndStops)
{
    http.answer("https://agent.example.org/", R"({"stop_reason": "pause_turn", "content": [{"type": "text", "text": "x"}]})");
    EXPECT_TRUE(AgentClient(http).ask(makeAgent("claude"), kKey, {}));
    EXPECT_LE(http.state->requests.size(), 10); // Each one is paid.
}

TEST_F(AgentTest, ARefusalOrACutAnswerIsAnError)
{
    for (const char* reason : {"refusal", "max_tokens", "schema_enforcement_failed"}) {
        http.answer("https://agent.example.org/", QByteArray(R"({"content": [{"type": "text", "text": "{}"}], "stop_reason": ")") + reason + "\"}");
        EXPECT_FALSE(AgentClient(http).ask(makeAgent("claude"), kKey, {})) << reason;
    }
    http.answer("https://agent.example.org/", R"({"output": [{"content": [{"type": "refusal", "refusal": "no"}]}]})");
    EXPECT_FALSE(AgentClient(http).ask(makeAgent("responses"), kKey, {}));
}

TEST_F(AgentTest, TheSchemaIsSentInTheFormOfEachAgent)
{
    ModelRequest request;
    request.schema = objectSchema({{QStringLiteral("words"), textSchema(9)}});
    for (const char* protocol : {"claude", "responses", "gemini", "mistral", "chat"}) {
        const auto body = findProtocol(QLatin1String(protocol))->body(QStringLiteral("m"), request);
        const QByteArray text = QJsonDocument(body).toJson(QJsonDocument::Compact);
        EXPECT_TRUE(text.contains(R"("words":{)")) << protocol;
        EXPECT_EQ(text.contains("maxLength"), qstrcmp(protocol, "claude") != 0) << protocol; // Claude refuses the limits.
    }
}

TEST_F(AgentTest, ALocalServerNeedsNoKey)
{
    Source ollama = makeAgent("chat", "http://127.0.0.1:11434");
    ollama.auth.clear();
    ollama.options[QStringLiteral("local")] = true;
    http.answer("http://127.0.0.1:11434/", R"({"choices": [{"message": {"content": "{\"a\": 1}"}}]})");
    const auto answer = AgentClient(http).ask(ollama, {}, {});
    ASSERT_TRUE(answer);
    EXPECT_EQ(objectOf(answer->text)->value(QStringLiteral("a")).toInt(), 1);
    EXPECT_FALSE(http.state->requests.first().headers.contains("Authorization"));
    EXPECT_TRUE(http.state->requests.first().allowPrivate);
}

TEST_F(AgentTest, TheAbilitiesDecideTheUse)
{
    EXPECT_TRUE(abilitiesOf(makeAgent("claude")).answers);
    EXPECT_TRUE(abilitiesOf(makeAgent("mcp")).search);
    EXPECT_FALSE(abilitiesOf(makeAgent("mcp")).answers);
    EXPECT_FALSE(abilitiesOf(makeAgent("chat")).search);
    EXPECT_FALSE(abilitiesOf(makeAgent("perplexity")).answers);
    EXPECT_FALSE(isAgentProtocol(QStringLiteral("grpc")));
    EXPECT_FALSE(search(makeAgent("chat")));
    EXPECT_TRUE(http.state->requests.isEmpty());
}

TEST_F(AgentTest, OnlyRealAndSafePagesBecomeResults)
{
    http.answer("https://agent.example.org/", R"({"content": [{"type": "text", "text": "See https://invented.example.org/", "citations": [
        {"url": "https://pages.example.org/a", "title": "A"}, {"url": "https://pages.example.org/a", "title": "Again"},
        {"url": "javascript:alert(1);", "title": "Bad"}, {"url": "/relative", "title": "Bad"}, {"url": "file:///etc/passwd", "title": "Bad"},
        {"url": "https://pages.example.org/c", "title": ""}]}]})");
    const auto results = search(makeAgent("claude"));
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 2);
    EXPECT_EQ(results->at(0).title, QStringLiteral("A"));
    EXPECT_EQ(results->at(1).title, QStringLiteral("pages.example.org"));
}

TEST_F(AgentTest, TheCriteriaAreGivenToAModelOnly)
{
    SearchQuery query = words("verne");
    query.extensions = {QStringLiteral("epub")};
    query.language = QStringLiteral("fr");
    query.maxSize = 5 << 20;
    static_cast<void>(search(makeAgent("claude"), query));
    static_cast<void>(search(makeAgent("perplexity"), query));
    ASSERT_EQ(http.state->requests.size(), 2);
    EXPECT_TRUE(http.state->requests[0].body.contains("epub"));
    EXPECT_TRUE(http.state->requests[0].body.contains("5.0 MiB"));
    EXPECT_EQ(bodyOf(http.state->requests[1])[QStringLiteral("query")].toString(), QStringLiteral("verne"));
}

TEST_F(AgentTest, GoogleAsksForALinkToItsSearch)
{
    http.answer("https://agent.example.org/", R"({"steps": [{"type": "model_output", "content": [
        {"text": "A", "annotations": [{"type": "url_citation", "url": "https://pages.example.org/a", "title": "A"}]}]}]})");
    const auto results = search(makeAgent("gemini"));
    ASSERT_TRUE(results);
    ASSERT_EQ(results->size(), 2);
    EXPECT_TRUE(results->last().opensSearch);
    EXPECT_EQ(results->last().url.host(), QStringLiteral("www.google.com"));
}

TEST_F(AgentTest, WithoutAKeyNothingIsSent)
{
    AgentLedger counter(at(QStringLiteral("usage.json")));
    const AgentAccess access{counter, [] { return 0; }};
    const auto results = AgentProvider(http, access).search({makeAgent("claude"), words("a"), {}, {}});
    ASSERT_FALSE(results);
    EXPECT_EQ(results.error().code, ErrorCode::Auth);
    EXPECT_TRUE(http.state->requests.isEmpty());
    EXPECT_EQ(counter.usage(QStringLiteral("agent-test")).requests, 0);
}

// ---- Usage --------------------------------------------------------------------------------------------------

TEST_F(AgentTest, TheMonthlyLimitStopsTheRequests)
{
    http.answer("https://agent.example.org/", R"({"content": [], "usage": {"input_tokens": 100, "output_tokens": 10}})");
    EXPECT_TRUE(search(makeAgent("claude"), words("a"), 2));
    EXPECT_TRUE(search(makeAgent("claude"), words("b"), 2)); // The file remembers the first one.
    const auto refused = search(makeAgent("claude"), words("c"), 2);
    ASSERT_FALSE(refused);
    EXPECT_EQ(refused.error().code, ErrorCode::Blocked);
    EXPECT_EQ(http.state->requests.size(), 2);
    const auto usage = ledger->usage(QStringLiteral("agent-test"));
    EXPECT_EQ(usage.requests, 2);
    EXPECT_EQ(usage.inputTokens, 200);
    EXPECT_EQ(usage.outputTokens, 20);
    EXPECT_EQ(ledger->usage(QStringLiteral("other")).requests, 0);
}

TEST_F(AgentTest, ADamagedUsageFileIsReplaced)
{
    ASSERT_TRUE(writeFile(at(QStringLiteral("usage.json")), "{broken"));
    AgentLedger counter(at(QStringLiteral("usage.json")));
    EXPECT_TRUE(counter.reserve(QStringLiteral("a"), 1));
    EXPECT_EQ(AgentLedger(at(QStringLiteral("usage.json"))).usage(QStringLiteral("a")).requests, 1);
}

// ---- Verification of the connection -------------------------------------------------------------------------

TEST_F(AgentTest, TheCheckListsTheModelsForFree)
{
    http.answer("https://agent.example.org/v1/models", R"({"data": [{"id": "b"}, {"id": "a"}, {"id": "a"}]})");
    const auto check = AgentClient(http).check(makeAgent("claude"), kKey);
    ASSERT_TRUE(check) << errorOf(check);
    EXPECT_EQ(check->models, QStringList({QStringLiteral("a"), QStringLiteral("b")}));
    EXPECT_EQ(http.state->requests.first().method, "GET");
    http.answer("https://agent.example.org/v1beta/models", R"({"models": [{"name": "models/g-1"}]})");
    EXPECT_EQ(AgentClient(http).check(makeAgent("gemini"), kKey)->models, QStringList(QStringLiteral("g-1")));
    EXPECT_FALSE(AgentClient(http).check(makeAgent("perplexity"), kKey)->verified); // No free way.
    EXPECT_EQ(AgentClient(http).check(makeAgent("claude"), {}).error().code, ErrorCode::Auth);
}

TEST_F(AgentTest, ALocalServerMustHaveTheModel)
{
    Source ollama = makeAgent("chat", "http://127.0.0.1:11434");
    ollama.auth.clear();
    ollama.options[QStringLiteral("local")] = true;
    http.answer("http://127.0.0.1:11434/v1/models", R"({"data": [{"id": "other"}]})");
    EXPECT_EQ(AgentClient(http).check(ollama, {}).error().code, ErrorCode::NotFound);
    http.answer("http://127.0.0.1:11434/v1/models", R"({"data": [{"id": "test-model"}]})");
    EXPECT_TRUE(AgentClient(http).check(ollama, {}));
}

TEST(AgentMonitorTest, RemembersTheStateOfEachAgent)
{
    AgentMonitor monitor([](const Source& agent, const std::stop_token&) -> Result<AgentClient::Check> {
        if (agent.id == QLatin1String("good")) {
            return AgentClient::Check{QStringLiteral("MCP 2026-07-28"), {}, true};
        }
        return fail(agent.id == QLatin1String("locked") ? ErrorCode::Auth : ErrorCode::Network, QStringLiteral("because"));
    });
    using Phase = AgentMonitor::Phase;
    EXPECT_EQ(monitor.state(QStringLiteral("good")).phase, Phase::Unknown);
    monitor.check({makeSource("good"), makeSource("locked"), makeSource("down")});
    EXPECT_EQ(monitor.state(QStringLiteral("good")).phase, Phase::Checking);
    const auto phase = [&](const char* id) { return monitor.state(QLatin1String(id)).phase; };
    ASSERT_TRUE(QTest::qWaitFor([&] { return phase("good") != Phase::Checking && phase("locked") != Phase::Checking && phase("down") != Phase::Checking; }, 3000));
    EXPECT_EQ(phase("good"), Phase::Connected);
    EXPECT_EQ(phase("locked"), Phase::NeedsKey);
    EXPECT_EQ(phase("down"), Phase::Failed);
    EXPECT_EQ(monitor.state(QStringLiteral("down")).detail, QStringLiteral("because"));
    monitor.forget(QStringLiteral("down"));
    EXPECT_EQ(phase("down"), Phase::Unknown);
    monitor.close();
    monitor.check({makeSource("late")});
    EXPECT_EQ(phase("late"), Phase::Unknown);
}

TEST(AgentMonitorTest, ClosingInterruptsTheVerifications)
{
    AgentMonitor monitor([](const Source&, const std::stop_token& stop) -> Result<AgentClient::Check> {
        while (!stop.stop_requested()) {
            QThread::msleep(5);
        }
        return fail(ErrorCode::Cancelled, {});
    });
    monitor.check({makeSource("a"), makeSource("b")});
    monitor.close(); // Would never return without the interruption.
    SUCCEED();
}

// ---- Model Context Protocol, client -------------------------------------------------------------------------

/// Server of one generation of the protocol.
class FakeMcp : public HttpClient
{
public:
    bool modern{true};
    bool stream{false};
    QByteArray tools{R"([{"name": "fetch", "inputSchema": {}},
        {"name": "web_search", "inputSchema": {"properties": {"query": {"type": "string"}, "limit": {"type": "integer", "maximum": 5}}, "required": ["query"]}}])"};
    QByteArray result{R"({"content": [{"type": "text", "text": "Title: Page A\nURL: https://pages.example.org/a\nText: An extract"}]})"};
    QStringList methods;
    QJsonObject arguments;
    QList<HttpRequest> requests;

    Result<HttpResponse> send(const HttpRequest& request, std::stop_token) override
    {
        requests.append(request);
        const auto message = bodyOf(request);
        const QString method = message[QStringLiteral("method")].toString();
        methods.append(method);
        const auto reply = [&](const QByteArray& body, const char* member = "result") {
            QByteArray text = R"({"jsonrpc": "2.0", "id": )" + QByteArray::number(message[QStringLiteral("id")].toInt()) + ", \"" + member + "\": " + body + '}';
            QMap<QByteArray, QByteArray> headers{{"content-type", stream ? "text/event-stream" : "application/json"}, {"mcp-session-id", modern ? "" : "session-1"}};
            text.replace('\n', ' '); // An event has one line.
            text = stream ? ": hello\r\nevent: message\r\ndata: " + text + "\r\n\r\n" : text;
            return HttpResponse{200, {}, headers, text};
        };
        if (method == QLatin1String("server/discover")) {
            return modern ? reply(R"({"supportedVersions": ["2026-07-28"]})") : reply(R"({"code": -32601, "message": "Method not found"})", "error");
        }
        if (method == QLatin1String("initialize")) {
            return reply(R"({"protocolVersion": "2025-06-18", "serverInfo": {"name": "old"}})");
        }
        if (method == QLatin1String("tools/list")) {
            return reply("{\"tools\": " + tools + '}');
        }
        if (method == QLatin1String("tools/call")) {
            arguments = message[QStringLiteral("params")][QStringLiteral("arguments")].toObject();
            return reply(result);
        }
        return HttpResponse{202, {}, {}, {}};
    }
};

McpEndpoint endpoint()
{
    McpEndpoint value;
    value.url = QUrl(QStringLiteral("https://mcp.example.org/mcp"));
    value.headers = {{"Authorization", "Bearer s3cret"}};
    return value;
}

class McpClientTest : public TestWithParam<std::tuple<bool, bool>>
{
};

TEST_P(McpClientTest, FindsTheToolAndSearches)
{
    FakeMcp server;
    std::tie(server.modern, server.stream) = GetParam();
    McpClient client(server, endpoint());
    const auto answer = client.search(QStringLiteral("verne"), 20);
    ASSERT_TRUE(answer) << errorOf(answer);
    ASSERT_EQ(answer->citations.size(), 1);
    EXPECT_EQ(answer->citations.first().title, QStringLiteral("Page A"));
    EXPECT_EQ(answer->citations.first().excerpt, QStringLiteral("An extract"));
    EXPECT_EQ(server.arguments[QStringLiteral("query")].toString(), QStringLiteral("verne"));
    EXPECT_EQ(server.arguments[QStringLiteral("limit")].toInt(), 5); // The maximum of the schema.
    EXPECT_EQ(server.methods.contains(QStringLiteral("initialize")), !server.modern);
    EXPECT_EQ(server.methods.contains(QStringLiteral("notifications/initialized")), !server.modern);
    EXPECT_EQ(server.requests.last().headers.value("Mcp-Session-Id"), server.modern ? "" : "session-1");
    EXPECT_EQ(server.requests.last().headers.value("MCP-Protocol-Version"), server.modern ? "2026-07-28" : "2025-06-18");
    for (const auto& request : server.requests) {
        EXPECT_EQ(request.headers.value("Authorization"), "Bearer s3cret");
        EXPECT_FALSE(request.redirects);
    }
}
INSTANTIATE_TEST_SUITE_P(Generations, McpClientTest, Combine(Bool(), Bool()), [](const TestParamInfo<std::tuple<bool, bool>>& item) {
    return std::string(std::get<0>(item.param) ? "Modern" : "Legacy") + (std::get<1>(item.param) ? "Stream" : "Json");
});

TEST(McpToolTest, OnlyATextSearchIsUsed)
{
    FakeMcp server;
    server.tools = R"([{"name": "delete_all", "inputSchema": {"properties": {"id": {"type": "string"}}, "required": ["id"]}}])";
    EXPECT_FALSE(McpClient(server, endpoint()).search(QStringLiteral("a"), 5));
    EXPECT_FALSE(server.methods.contains(QStringLiteral("tools/call")));
    server.tools = R"([{"name": "search_by_number", "inputSchema": {"properties": {"n": {"type": "integer"}}, "required": ["n"]}}])";
    EXPECT_FALSE(McpClient(server, endpoint()).search(QStringLiteral("a"), 5));
    EXPECT_FALSE(server.methods.contains(QStringLiteral("tools/call")));
    server.tools = R"([{"name": "search_code"}, {"name": "docs", "inputSchema": {"properties": {"question": {"type": "string"}}}}])";
    auto chosen = endpoint();
    chosen.tool = QStringLiteral("docs");
    EXPECT_TRUE(McpClient(server, chosen).search(QStringLiteral("a"), 5));
    EXPECT_EQ(server.arguments[QStringLiteral("question")].toString(), QStringLiteral("a"));
}

TEST(McpToolTest, TheErrorOfAToolIsReported)
{
    FakeMcp server;
    server.result = R"({"isError": true, "content": [{"type": "text", "text": "rate limit"}]})";
    const auto answer = McpClient(server, endpoint()).search(QStringLiteral("a"), 5);
    ASSERT_FALSE(answer);
    EXPECT_TRUE(answer.error().message.contains(QLatin1String("rate limit")));
}

TEST(McpToolTest, ARefusedKeyIsNotTriedAgain)
{
    StubHttpClient http;
    http.answer("https://mcp.example.org/", "", 401);
    const auto server = McpClient(http, endpoint()).connect();
    ASSERT_FALSE(server);
    EXPECT_EQ(server.error().code, ErrorCode::Auth);
    EXPECT_EQ(http.state->requests.size(), 1);
}

struct PagesCase
{
    const char* name;
    const char* result;
    const char* title;
};
void PrintTo(const PagesCase& item, std::ostream* stream) { *stream << item.name; }

class PagesTest : public TestWithParam<PagesCase>
{
};

TEST_P(PagesTest, AreFoundInEveryForm)
{
    const auto pages = pagesOf(json(GetParam().result));
    ASSERT_EQ(pages.size(), 1);
    EXPECT_EQ(pages.first().url, QUrl(QStringLiteral("https://p.org/a")));
    EXPECT_EQ(pages.first().title, QLatin1String(GetParam().title));
}
INSTANTIATE_TEST_SUITE_P(Forms, PagesTest, Values(
    PagesCase{"Structured", R"({"structuredContent": {"results": [{"title": "A", "contentUrl": "https://p.org/a"}, {"url": "javascript:x"}]}})", "A"},
    PagesCase{"JsonText", R"({"content": [{"type": "text", "text": "[{\"name\": \"A\", \"link\": \"https://p.org/a\"}]"}]})", "A"},
    PagesCase{"Fields", R"({"content": [{"type": "text", "text": "**Title:** A\n**URL:** https://p.org/a"}]})", "A"},
    PagesCase{"Markdown", R"({"content": [{"type": "text", "text": "- [A](https://p.org/a) is good"}]})", "A"},
    PagesCase{"BareAddress", R"({"content": [{"type": "text", "text": "See https://p.org/a"}]})", "p.org/a"},
    PagesCase{"ResourceLink", R"({"content": [{"type": "resource_link", "uri": "https://p.org/a", "name": "A"}]})", "A"}),
    caseName<PagesCase>);

// ---- Model Context Protocol, server -------------------------------------------------------------------------

class McpServerTest : public Test
{
protected:
    [[nodiscard]] QJsonObject send(const QByteArray& line) const { return QJsonDocument::fromJson(server.handle(line)).object(); }

    McpServer server{QStringLiteral("Search"), {{QStringLiteral("echo"), QStringLiteral("Echo"), QStringLiteral("Repeats"), objectSchema({{QStringLiteral("q"), textSchema(9)}}),
        [](const QJsonObject& arguments) -> Result<QJsonObject> {
            const QString text = arguments[QStringLiteral("q")].toString();
            return text.isEmpty() ? Result<QJsonObject>(fail(ErrorCode::InvalidArgument, QStringLiteral("no words"))) : QJsonObject{{QStringLiteral("said"), text}};
        }}}};
};

TEST_F(McpServerTest, SpeaksBothGenerations)
{
    EXPECT_EQ(send(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})")[QStringLiteral("result")][QStringLiteral("protocolVersion")].toString(),
              QStringLiteral("2025-06-18"));
    EXPECT_EQ(send(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"1999-01-01"}})")[QStringLiteral("result")][QStringLiteral("protocolVersion")].toString(),
              QStringLiteral("2025-11-25"));
    const auto modern = send(R"({"jsonrpc":"2.0","id":"x","method":"tools/list","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28"}}})");
    EXPECT_EQ(modern[QStringLiteral("id")].toString(), QStringLiteral("x"));
    EXPECT_EQ(modern[QStringLiteral("result")][QStringLiteral("resultType")].toString(), QStringLiteral("complete"));
    EXPECT_EQ(modern[QStringLiteral("result")][QStringLiteral("tools")][0][QStringLiteral("name")].toString(), QStringLiteral("echo"));
    EXPECT_TRUE(server.handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").isEmpty());
}

TEST_F(McpServerTest, RunsATool)
{
    const auto good = send(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"echo","arguments":{"q":"hi"}}})").value(QStringLiteral("result"));
    EXPECT_FALSE(good[QStringLiteral("isError")].toBool());
    EXPECT_EQ(good[QStringLiteral("structuredContent")][QStringLiteral("said")].toString(), QStringLiteral("hi"));
    const auto bad = send(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"echo"}})").value(QStringLiteral("result"));
    EXPECT_TRUE(bad[QStringLiteral("isError")].toBool());
}

TEST_F(McpServerTest, ErrorsHaveTheirCode)
{
    const auto code = [this](const QByteArray& line) { return send(line)[QStringLiteral("error")][QStringLiteral("code")].toInt(); };
    EXPECT_EQ(code("{oops"), -32700);
    EXPECT_EQ(code(R"({"id":1})"), -32600);
    EXPECT_EQ(code(R"({"jsonrpc":"2.0","id":1,"method":"rm"})"), -32601);
    EXPECT_EQ(code(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"rm"}})"), -32602);
    EXPECT_EQ(code(R"({"jsonrpc":"2.0","id":1,"method":"tools/list","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2099-01-01"}}})"), -32022);
}

/// The client and the server of this program understand each other.
TEST_F(McpServerTest, TheClientOfThisProgramUnderstandsIt)
{
    MockHttpClient http;
    EXPECT_CALL(http, send).WillRepeatedly([this](const HttpRequest& request, const std::stop_token&) -> Result<HttpResponse> {
        return HttpResponse{200, {}, {{"content-type", "application/json"}}, server.handle(request.body)};
    });
    auto target = endpoint();
    target.tool = QStringLiteral("echo");
    McpClient client(http, target);
    const auto connected = client.connect();
    ASSERT_TRUE(connected) << errorOf(connected);
    EXPECT_EQ(connected->version, QStringLiteral("2026-07-28"));
    const auto answer = client.search(QStringLiteral("hello"), 3);
    ASSERT_TRUE(answer) << errorOf(answer);
    EXPECT_TRUE(answer->text.contains(QLatin1String("hello")));
}

} // namespace
