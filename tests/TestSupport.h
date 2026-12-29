/// @file TestSupport.h
/// Fixtures, mocks and stubs shared by the test suites.
#pragma once

#include "core/Database.h"
#include "core/Provider.h"
#include "core/Services.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include <gmock/gmock.h>

#include <atomic>
#include <ostream>
#include <thread>

#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

// Readable values in the messages of GoogleTest.
inline void PrintTo(const QString& text, std::ostream* stream)
{
    *stream << '"' << text.toStdString() << '"';
}
inline void PrintTo(const QUrl& url, std::ostream* stream)
{
    *stream << url.toString().toStdString();
}

namespace mse {

inline void PrintTo(const Error& error, std::ostream* stream)
{
    *stream << int(error.code) << ' ' << error.message.toStdString();
}

namespace testing_support {

class MockHttpClient : public HttpClient
{
public:
    MOCK_METHOD(Result<HttpResponse>, send, (const HttpRequest&, std::stop_token), (override));
};

/// eD2k engine in memory: it is connected at once, and each search ends at its second reading.
class FakeEd2k : public Ed2kBackend
{
public:
    struct State
    {
        QMutex mutex;
        Status started;
        Ed2kStatus status;
        QString directory;
        QList<Ed2kServer> servers;
        SearchQuery query;
        QList<SearchResult> results;
        int readings{0};
        int more{0};
        int closed{0};
        int stops{0};
        QStringList links;
        QStringList actions;
        QList<Transfer> transfers;
        QList<QPair<bool, bool>> networks; ///< Each change: servers, Kad.
    };

    Status start(const QString& directory) override
    {
        const QMutexLocker lock(&state->mutex);
        state->directory = directory;
        state->status.running = bool(state->started);
        return state->started;
    }
    void stop() override { ++state->stops; }
    Ed2kStatus status() override
    {
        const QMutexLocker lock(&state->mutex);
        return state->status;
    }
    void setNetworks(bool servers, bool kad) override
    {
        const QMutexLocker lock(&state->mutex);
        state->networks.append({servers, kad});
        state->status.connected = servers && state->status.servers > 0;
        state->status.server = QStringLiteral("Test server");
        state->status.kadRunning = state->status.kadConnected = kad;
    }
    void setLimits(int, int) override {}
    bool addServer(const Ed2kServer& server) override
    {
        const QMutexLocker lock(&state->mutex);
        state->servers.append(server);
        ++state->status.servers;
        return true;
    }
    Result<quint32> search(const SearchQuery& query) override
    {
        const QMutexLocker lock(&state->mutex);
        state->query = query;
        state->readings = 0;
        return 7;
    }
    Answer results(quint32) override
    {
        const QMutexLocker lock(&state->mutex);
        return {++state->readings < 2 + state->more, state->results};
    }
    void more(quint32) override { ++state->more; }
    void closeSearch(quint32) override { ++state->closed; }
    QList<Transfer> transfers() override
    {
        const QMutexLocker lock(&state->mutex);
        return state->transfers;
    }
    bool addLink(const QString& link) override
    {
        const QMutexLocker lock(&state->mutex);
        const bool known = state->links.contains(link);
        state->links.append(link);
        return !known;
    }
    bool pause(const QString& hash) override { return act(QStringLiteral("pause ") + hash); }
    bool resume(const QString& hash) override { return act(QStringLiteral("resume ") + hash); }
    bool remove(const QString& hash) override { return act(QStringLiteral("remove ") + hash); }

    std::shared_ptr<State> state = std::make_shared<State>();

private:
    bool act(const QString& action)
    {
        const QMutexLocker lock(&state->mutex);
        state->actions.append(action);
        return true;
    }
};

/// Tor that only speaks its control protocol.
class FakeTor : public TorBackend
{
public:
    struct State
    {
        QMutex mutex;
        QList<QByteArray> commands;
        QByteArray configuration;
        int progress{100};
        int step{0}; ///< Added to the progress at each question.
        bool joined{false};
    };

    int start(const QString& configuration) override
    {
        state->configuration = readFile(configuration).value_or(QByteArray());
        int ends[2];
        if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) {
            return -1;
        }
        m_thread = std::jthread([shared = state, end = ends[1]] { serve(*shared, end); });
        return ends[0];
    }
    void join() override
    {
        m_thread.join();
        state->joined = true;
    }

    std::shared_ptr<State> state = std::make_shared<State>();

private:
    static void serve(State& state, int end)
    {
        QByteArray input;
        char buffer[512];
        for (ssize_t count = 0; (count = ::recv(end, buffer, sizeof buffer, 0)) > 0;) {
            input.append(buffer, qsizetype(count));
            for (qsizetype line = 0; (line = input.indexOf("\r\n")) >= 0; input.remove(0, line + 2)) {
                const QByteArray command = input.left(line);
                const QMutexLocker lock(&state.mutex);
                state.commands.append(command);
                QByteArray answer = "250 OK\r\n";
                if (command == "GETINFO status/bootstrap-phase") {
                    answer = "250-status/bootstrap-phase=NOTICE BOOTSTRAP PROGRESS=" + QByteArray::number(state.progress) + " TAG=x SUMMARY=\"Step\"\r\n250 OK\r\n";
                    state.progress = std::min(100, state.progress + state.step);
                } else if (command == "GETINFO net/listeners/socks") {
                    answer = "250-net/listeners/socks=\"127.0.0.1:43210\"\r\n250 OK\r\n";
                }
                static_cast<void>(::send(end, answer.constData(), size_t(answer.size()), MSG_NOSIGNAL));
            }
        }
        ::close(end);
    }

    std::jthread m_thread;
};

/// Local model that answers with prepared texts.
class FakeI2p : public I2pBackend
{
public:
    struct Shared
    {
        QMutex mutex;
        Status started;
        State state;
        QStringList options;
        quint16 port{0};
        std::atomic<int> stops{0};
    };

    Status start(const QString&, const QStringList& options, quint16 port) override
    {
        const QMutexLocker lock(&shared->mutex);
        shared->options = options;
        shared->port = port;
        shared->state.running = bool(shared->started);
        return shared->started;
    }
    State state() override
    {
        const QMutexLocker lock(&shared->mutex);
        return shared->state;
    }
    void stop() override { ++shared->stops; }

    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
};

/// Node of Hyphanet that connects to nothing.
class FakeHyphanet : public HyphanetBackend
{
public:
    struct Shared
    {
        QMutex mutex;
        Status started;
        State state;
        QByteArray configuration;
        int starts{0};
        std::atomic<int> stops{0};
    };

    Status start(const QString& directory, quint16) override
    {
        const QMutexLocker lock(&shared->mutex);
        shared->configuration = readFile(directory + QStringLiteral("/freenet.ini")).value_or(QByteArray());
        shared->state.running = bool(shared->started);
        ++shared->starts;
        return shared->started;
    }
    State state() override
    {
        const QMutexLocker lock(&shared->mutex);
        return shared->state;
    }
    void stop() override
    {
        const QMutexLocker lock(&shared->mutex);
        shared->state.running = false;
        ++shared->stops;
    }

    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
};

class FakeLlm : public LlmBackend
{
public:
    struct State
    {
        QMutex mutex;
        QStringList loaded;
        int unloaded{0};
        QStringList answers; ///< Given in this order. The last one is repeated.
        QList<ModelRequest> requests;
        QStringList grammars;
    };

    Status load(const QString& path, int) override
    {
        const QMutexLocker lock(&state->mutex);
        state->loaded.append(path);
        return {};
    }
    void unload() override { ++state->unloaded; }
    Result<QString> generate(const QString& system, const QString& user, const QString& grammar, int maxTokens, const std::stop_token& stop) override
    {
        const QMutexLocker lock(&state->mutex);
        ModelRequest request;
        request.system = system;
        request.user = user;
        request.maxTokens = maxTokens;
        state->requests.append(request);
        state->grammars.append(grammar);
        if (stop.stop_requested() || state->answers.isEmpty()) {
            return fail(ErrorCode::Cancelled, QStringLiteral("no answer"));
        }
        return state->answers.size() > 1 ? state->answers.takeFirst() : state->answers.first();
    }

    std::shared_ptr<State> state = std::make_shared<State>();
};

class MockProvider : public SearchProvider
{
public:
    MOCK_METHOD(Result<QList<SearchResult>>, search, (const SearchContext&), (override));
};

class MockProviderFactory : public ProviderFactory
{
public:
    MOCK_METHOD(std::unique_ptr<SearchProvider>, create, (SourceKind), (override));
};

class MockSecretStore : public SecretStore
{
public:
    MOCK_METHOD(Result<Credentials>, read, (const QString&), (override));
    MOCK_METHOD(Status, write, (const QString&, const Credentials&), (override));
    MOCK_METHOD(Status, clear, (), (override));
    MOCK_METHOD(bool, isPersistent, (), (const, override));
};

/// Answers from a table of address prefixes, and remembers the requests. Thread-safe.
class StubHttpClient : public HttpClient
{
public:
    struct State
    {
        QMutex mutex;
        QMap<QString, HttpResponse> answers;
        QList<HttpRequest> requests;
    };

    Result<HttpResponse> send(const HttpRequest& request, std::stop_token) override
    {
        const QMutexLocker lock(&state->mutex);
        state->requests.append(request);
        const QString address = request.url.toString();
        for (auto it = state->answers.cend(); it != state->answers.cbegin();) { // The longest prefix comes last.
            --it;
            if (address.startsWith(it.key())) {
                HttpResponse response = *it;
                response.url = response.url.isEmpty() ? request.url : response.url;
                if (request.receiver && response.status == 200) {
                    request.receiver(response, response.body.constData(), response.body.size());
                    response.body.clear();
                }
                return response;
            }
        }
        return fail(ErrorCode::Network, QStringLiteral("no route to %1").arg(request.url.host()));
    }
    void answer(const char* prefix, const QByteArray& body, int status = 200)
    {
        state->answers[QLatin1String(prefix)] = {status, {}, {}, body};
    }
    /// Shared, so that a test keeps access after giving the client to Services.
    std::shared_ptr<State> state = std::make_shared<State>();
};

/// HTTP server on the loopback interface, for the tests of the real client.
class LocalServer
{
public:
    using Handler = std::function<QByteArray(const QByteArray& request)>;

    explicit LocalServer(Handler handler) : m_handler(std::move(handler))
    {
        m_socket = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof address;
        if (::bind(m_socket, reinterpret_cast<sockaddr*>(&address), length) != 0 || ::listen(m_socket, 16) != 0 ||
            ::getsockname(m_socket, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
            qFatal("The test server cannot start");
        }
        m_port = ntohs(address.sin_port);
        m_thread = std::jthread([this](const std::stop_token& stop) { serve(stop); });
    }
    ~LocalServer()
    {
        m_thread.request_stop();
        m_thread.join();
        ::close(m_socket);
    }
    LocalServer(const LocalServer&) = delete;
    LocalServer& operator=(const LocalServer&) = delete;

    [[nodiscard]] QUrl url(const QString& path = QStringLiteral("/")) const
    {
        return QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(m_port).arg(path));
    }
    [[nodiscard]] int port() const { return m_port; }
    [[nodiscard]] int requests() const { return m_requests; }

    static QByteArray reply(const QByteArray& body, const QByteArray& headers = {}, const QByteArray& status = "200 OK")
    {
        return "HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size()) +
               "\r\nConnection: close\r\n" + headers + "\r\n" + body;
    }

private:
    void serve(const std::stop_token& stop)
    {
        while (!stop.stop_requested()) {
            pollfd waiting{m_socket, POLLIN, 0};
            if (::poll(&waiting, 1, 20) <= 0) {
                continue;
            }
            const int client = ::accept(m_socket, nullptr, nullptr);
            const timeval limit{2, 0};
            ::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
            QByteArray request;
            char buffer[4096];
            while (!complete(request)) {
                const auto count = ::recv(client, buffer, sizeof buffer, 0);
                if (count <= 0) {
                    break;
                }
                request.append(buffer, qsizetype(count));
            }
            ++m_requests;
            const QByteArray answer = m_handler(request);
            static_cast<void>(::send(client, answer.constData(), size_t(answer.size()), MSG_NOSIGNAL));
            ::close(client);
        }
    }
    static bool complete(const QByteArray& request)
    {
        const auto end = request.indexOf("\r\n\r\n");
        if (end < 0) {
            return false;
        }
        const auto header = request.toLower().indexOf("content-length:");
        const qsizetype length = header < 0 || header > end ? 0 : request.mid(header + 15, request.indexOf('\r', header) - header - 15).trimmed().toInt();
        return request.size() >= end + 4 + length;
    }

    Handler m_handler;
    int m_socket{-1};
    int m_port{0};
    std::atomic<int> m_requests{0};
    std::jthread m_thread;
};

/// Test with a temporary directory.
class DirectoryTest : public ::testing::Test
{
protected:
    void SetUp() override { ASSERT_TRUE(directory.isValid()); }
    [[nodiscard]] QString at(const QString& name) const { return directory.filePath(name); }
    [[nodiscard]] Paths paths() const { return {at(QStringLiteral("config")), at(QStringLiteral("data"))}; }
    QTemporaryDir directory;
};

/// Name of a case for INSTANTIATE_TEST_SUITE_P.
template <typename Case> std::string caseName(const ::testing::TestParamInfo<Case>& item)
{
    return std::string(item.param.name);
}

/// Description of the error of a result, for the assertions.
template <typename T> std::string errorOf(const Result<T>& result)
{
    return result ? std::string("success") : result.error().message.toStdString();
}

inline SearchResult makeResult(const char* title, const char* url, const char* source = "s")
{
    SearchResult result;
    result.title = QString::fromUtf8(title);
    result.url = QUrl(QString::fromUtf8(url));
    result.sourceId = result.sourceName = QString::fromUtf8(source);
    return result;
}

inline Source makeSource(const char* id, SourceKind kind = SourceKind::Json, const char* url = "https://example.org/?q={query}")
{
    Source source;
    source.id = QString::fromUtf8(id);
    source.name = source.id;
    source.kind = kind;
    source.url = QString::fromUtf8(url);
    source.rights = QStringLiteral("open");
    return source;
}

inline QJsonObject json(const char* text)
{
    return QJsonDocument::fromJson(text).object();
}

/// Content of a file server.met, in the format of eMule.
inline QByteArray serverMet(const QList<Ed2kServer>& servers)
{
    QByteArray data("\xe0");
    const auto append = [&data](auto number) {
        number = qToLittleEndian(number);
        data.append(reinterpret_cast<const char*>(&number), sizeof number);
    };
    const auto tag = [&](char name, const QString& text) {
        data.append('\x02');
        append(quint16(1));
        data.append(name);
        append(quint16(text.toUtf8().size()));
        data.append(text.toUtf8());
    };
    append(quint32(servers.size()));
    for (const auto& server : servers) {
        append(qToBigEndian(server.address)); // In network order.
        append(server.port);
        append(quint32(!server.name.isEmpty()) + quint32(!server.description.isEmpty()));
        if (!server.name.isEmpty()) {
            tag('\x01', server.name);
        }
        if (!server.description.isEmpty()) {
            tag('\x0b', server.description);
        }
    }
    return data;
}

/// Valid version 3 onion address (Ahmia).
inline constexpr char kOnion[] = "juhanurmihxlp77nkq76byazcldy2hlmovfu2epvl5ankdibsot4csyd.onion";

} // namespace testing_support
} // namespace mse
