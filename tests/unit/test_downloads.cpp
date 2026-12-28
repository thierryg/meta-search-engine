// Downloads: HTTP files, torrents, eD2k and Tor. Nothing leaves this computer.
#include "TestSupport.h"

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/bencode.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_info.hpp>

using namespace mse;
using namespace mse::testing_support;
using namespace testing;
using namespace std::chrono_literals;

namespace {

/// Real client that accepts the local test server.
class LocalClient final : public HttpClient
{
public:
    Result<HttpResponse> send(const HttpRequest& request, std::stop_token stop) override
    {
        HttpRequest copy = request;
        copy.allowPrivate = true;
        return m_client.send(copy, std::move(stop));
    }

private:
    CurlHttpClient m_client;
};

QByteArray randomData(qsizetype size)
{
    QByteArray data(size, Qt::Uninitialized);
    quint32 value = 12345;
    for (char& byte : data) {
        value = value * 1103515245 + 12345;
        byte = char(value >> 16);
    }
    return data;
}

} // namespace

// ---- Links --------------------------------------------------------------------------------------------------

TEST(LinkTest, Ed2kLinksSurviveTheRoundTrip)
{
    const QString hash = QStringLiteral("0123456789abcdef0123456789abcdef");
    const QUrl link = ed2kLink(hash, QStringLiteral("100% libre | é.pdf"), 42);
    EXPECT_EQ(linkText(link), QStringLiteral("ed2k://|file|100%25 libre _ é.pdf|42|") + hash + QStringLiteral("|/"));
    EXPECT_EQ(parseLink(linkText(link)), link);
    EXPECT_EQ(QUrl(link.toString(QUrl::FullyEncoded)), link); // As in the favorites.
    EXPECT_EQ(parseLink(QStringLiteral(" ED2K://|file|a%20b.zip|5|0123456789ABCDEF0123456789ABCDEF|h=X|/ ")), ed2kLink(hash, QStringLiteral("a b.zip"), 5));
    for (const char* wrong : {"ed2k://|file|a|x|0123456789abcdef0123456789abcdef|/", "ed2k://|server|1.2.3.4|5|/", "ed2k://|file|a|0|0123456789abcdef0123456789abcdef|/"}) {
        EXPECT_TRUE(parseLink(QLatin1String(wrong)).isEmpty()) << wrong;
    }
    EXPECT_EQ(parseLink(QStringLiteral("magnet:?xt=urn:btih:abc")).scheme(), QStringLiteral("magnet"));
}

TEST(LinkTest, OnlyFilesAreDownloaded)
{
    const auto link = [](const char* url) { return Downloads::linkOf(makeResult("x", url)).toString(); };
    EXPECT_EQ(link("https://a.org/page"), QString());
    EXPECT_EQ(link("https://a.org/index.html"), QString());
    EXPECT_EQ(link("https://pdf/"), QString());
    EXPECT_EQ(link("https://a.org/book.PDF?x=1"), QStringLiteral("https://a.org/book.PDF?x=1"));
    EXPECT_EQ(link("https://a.org/a.torrent"), QStringLiteral("https://a.org/a.torrent"));
    auto result = makeResult("x", "https://a.org/page");
    result.file = QUrl(QStringLiteral("https://a.org/get?id=1"));
    EXPECT_EQ(Downloads::linkOf(result), result.file);
    result.hash = QString(40, u'b');
    EXPECT_EQ(Downloads::linkOf(result).scheme(), QStringLiteral("magnet"));
    result.file = QUrl(QStringLiteral("https://a.org/get.torrent"));
    EXPECT_EQ(Downloads::linkOf(result), result.file); // It contains the trackers.
    result.opensSearch = true;
    EXPECT_TRUE(Downloads::linkOf(result).isEmpty());
}

TEST(FileNameTest, IsAlwaysSafe)
{
    EXPECT_EQ(safeFileName(QStringLiteral("../../etc/passwd")), QStringLiteral("_.._etc_passwd"));
    EXPECT_EQ(safeFileName(QStringLiteral("..")), QStringLiteral("download"));
    EXPECT_EQ(safeFileName(QStringLiteral(".bashrc")), QStringLiteral("bashrc"));
    EXPECT_EQ(safeFileName(QStringLiteral("a\nb\u202Efdp.exe")), QStringLiteral("a_b_fdp.exe"));
    const QString longName = safeFileName(QString(300, u'é') + QStringLiteral(".pdf"));
    EXPECT_LE(longName.toUtf8().size(), 200);
    EXPECT_TRUE(longName.endsWith(QLatin1String(".pdf")));
    HttpResponse response;
    response.url = QUrl(QStringLiteral("https://a.org/d%C3%A9j%C3%A0.pdf?x"));
    EXPECT_EQ(fileNameOf(response), QStringLiteral("déjà.pdf"));
    response.headers["content-disposition"] = "attachment; filename=\"a.pdf\"";
    EXPECT_EQ(fileNameOf(response), QStringLiteral("a.pdf"));
    response.headers["content-disposition"] = "attachment; filename=\"a.pdf\"; filename*=UTF-8''%C3%A9.pdf";
    EXPECT_EQ(fileNameOf(response), QStringLiteral("é.pdf"));
}

// ---- HTTP ---------------------------------------------------------------------------------------------------

class HttpDownloaderTest : public DirectoryTest
{
protected:
    void SetUp() override
    {
        DirectoryTest::SetUp();
        options = {at(QStringLiteral("done")), at(QStringLiteral("progress")), 2, 0};
        open();
    }
    void open() { downloader = std::make_unique<HttpDownloader>(client, [this] { return options; }, at(QStringLiteral("files.json"))); }
    Transfer waitFor(TransferState state)
    {
        Transfer last;
        const bool reached = QTest::qWaitFor([&] {
            last = downloader->transfers().value(0);
            return last.state == state;
        }, 6000);
        EXPECT_TRUE(reached) << int(last.state) << ' ' << last.error.toStdString();
        return last;
    }

    LocalClient client;
    HttpDownloadOptions options;
    std::unique_ptr<HttpDownloader> downloader;
    const QByteArray content = randomData(400000);
};

TEST_F(HttpDownloaderTest, AFileArrivesInItsFolder)
{
    const LocalServer server([this](const QByteArray&) { return LocalServer::reply(content, "Content-Disposition: attachment; filename=\"book.pdf\"\r\n"); });
    ASSERT_TRUE(writeFile(at(QStringLiteral("done/book.pdf")), "of the user"));
    ASSERT_TRUE(downloader->add(server.url(QStringLiteral("/get?id=1")), QStringLiteral("proposal")));
    const auto transfer = waitFor(TransferState::Finished);
    EXPECT_EQ(transfer.path, at(QStringLiteral("done/book (1).pdf"))); // Nothing is replaced.
    EXPECT_EQ(readFile(transfer.path), content);
    EXPECT_EQ(transfer.size, content.size());
    EXPECT_EQ(transfer.progress(), 1.0);
    EXPECT_FALSE(QFileInfo(transfer.path).isExecutable());
    EXPECT_TRUE(QDir(at(QStringLiteral("progress"))).isEmpty());
    open();
    ASSERT_TRUE(downloader->resumeSession());
    ASSERT_EQ(downloader->transfers().size(), 1);
    EXPECT_TRUE(downloader->transfers()[0].isComplete());
    ASSERT_TRUE(downloader->remove(transfer.id));
    EXPECT_TRUE(QFile::exists(transfer.path)); // Only its entry disappears.
    EXPECT_TRUE(downloader->transfers().isEmpty());
}

TEST_F(HttpDownloaderTest, AnInterruptedFileContinues)
{
    QMutex mutex;
    QList<QByteArray> ranges;
    const LocalServer server([&](const QByteArray& request) -> QByteArray {
        const QMutexLocker lock(&mutex);
        const auto at_ = request.indexOf("Range: bytes=");
        const qint64 start = at_ < 0 ? 0 : request.mid(at_ + 13, request.indexOf('-', at_) - at_ - 13).toLongLong();
        ranges.append(at_ < 0 ? "whole" : request.contains("If-Range: \"v1\"") ? "part" : "wrong");
        const QByteArray body = content.mid(start);
        const QByteArray sent = ranges.size() == 1 ? body.left(150000) : body; // The first connection is cut.
        return (start ? "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + QByteArray::number(start) + '-' + QByteArray::number(content.size() - 1) + '/' + QByteArray::number(content.size())
                      : QByteArray("HTTP/1.1 200 OK")) +
               "\r\nETag: \"v1\"\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + sent;
    });
    ASSERT_TRUE(downloader->add(server.url(QStringLiteral("/a.zip")), {}));
    EXPECT_EQ(readFile(waitFor(TransferState::Finished).path), content);
    EXPECT_EQ(ranges, (QList<QByteArray>{"whole", "part"}));
}

TEST_F(HttpDownloaderTest, AWebPageOrAnErrorIsExplained)
{
    const LocalServer server([](const QByteArray& request) {
        return request.startsWith("GET /gone") ? LocalServer::reply("<html>", {}, "404 Not Found") : LocalServer::reply("<html>login</html>", "Content-Type: text/html\r\n");
    });
    ASSERT_TRUE(downloader->add(server.url(QStringLiteral("/file.pdf")), {}));
    EXPECT_FALSE(downloader->add(server.url(QStringLiteral("/file.pdf")), {})); // Already there.
    EXPECT_TRUE(waitFor(TransferState::Failed).error.contains(QLatin1String("web page")));
    EXPECT_FALSE(QFile::exists(at(QStringLiteral("done/file.pdf"))));
    ASSERT_TRUE(downloader->remove(downloader->transfers()[0].id));
    EXPECT_TRUE(QDir(at(QStringLiteral("progress"))).isEmpty());
    ASSERT_TRUE(downloader->add(server.url(QStringLiteral("/gone.pdf")), {}));
    EXPECT_TRUE(waitFor(TransferState::Failed).error.contains(QLatin1String("404")));
}

TEST_F(HttpDownloaderTest, PauseKeepsTheDataAndRemoveDeletesIt)
{
    options.maxSpeed = 60000;
    const LocalServer server([this](const QByteArray& request) {
        const auto at_ = request.indexOf("Range: bytes=");
        const qint64 start = at_ < 0 ? 0 : request.mid(at_ + 13, request.indexOf('-', at_) - at_ - 13).toLongLong();
        return LocalServer::reply(content.mid(start), "ETag: \"v1\"\r\nContent-Range: bytes " + QByteArray::number(start) + "-399999/400000\r\n", start ? "206 Partial Content" : "200 OK");
    });
    ASSERT_TRUE(downloader->add(server.url(QStringLiteral("/a.zip")), {}));
    ASSERT_TRUE(QTest::qWaitFor([this] { return downloader->transfers()[0].done > 0; }, 4000));
    const QString id = downloader->transfers()[0].id;
    ASSERT_TRUE(downloader->pause(id));
    QTest::qWait(150);
    const Transfer paused = downloader->transfers()[0];
    EXPECT_EQ(paused.state, TransferState::Paused);
    EXPECT_GT(paused.done, 0);
    EXPECT_LT(paused.done, content.size());
    open(); // The program starts again: a pause is remembered.
    ASSERT_TRUE(downloader->resumeSession());
    EXPECT_EQ(downloader->transfers()[0].state, TransferState::Paused);
    EXPECT_EQ(downloader->transfers()[0].done, paused.done);
    options.maxSpeed = 0;
    ASSERT_TRUE(downloader->resume(id));
    EXPECT_EQ(readFile(waitFor(TransferState::Finished).path), content);

    options.maxSpeed = 60000;
    ASSERT_TRUE(downloader->add(server.url(QStringLiteral("/b.zip")), {}));
    ASSERT_TRUE(QTest::qWaitFor([this] { return downloader->transfers()[1].done > 0; }, 4000));
    ASSERT_TRUE(downloader->remove(downloader->transfers()[1].id));
    EXPECT_TRUE(QTest::qWaitFor([this] { return QDir(at(QStringLiteral("progress"))).isEmpty(); }, 3000));
    EXPECT_EQ(downloader->pause(QStringLiteral("http:none")).error().code, ErrorCode::NotFound);
}

// ---- BitTorrent ---------------------------------------------------------------------------------------------

class TorrentTest : public DirectoryTest
{
protected:
    void SetUp() override
    {
        DirectoryTest::SetUp();
        options.folder = at(QStringLiteral("done"));
        options.incomplete = at(QStringLiteral("progress"));
        options.dht = options.pex = options.lsd = options.openPort = false;
        options.seedPercent = 0;
        ASSERT_TRUE(writeFile(at(QStringLiteral("seed/Film/film.ogv")), content));
        ASSERT_TRUE(writeFile(at(QStringLiteral("seed/Film/readme.txt")), "Public domain"));
        lt::file_storage files;
        lt::add_files(files, at(QStringLiteral("seed/Film")).toStdString());
        lt::create_torrent creator(files, 16 * 1024);
        lt::set_piece_hashes(creator, at(QStringLiteral("seed")).toStdString());
        std::vector<char> buffer;
        lt::bencode(std::back_inserter(buffer), creator.generate());
        torrent = QByteArray(buffer.data(), qsizetype(buffer.size()));
    }
    /// Another client, which has the whole torrent.
    void seed()
    {
        lt::settings_pack pack;
        pack.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
        pack.set_bool(lt::settings_pack::enable_dht, false);
        pack.set_bool(lt::settings_pack::enable_lsd, false);
        pack.set_bool(lt::settings_pack::enable_upnp, false);
        pack.set_bool(lt::settings_pack::enable_natpmp, false);
        seeder = std::make_unique<lt::session>(lt::session_params(pack));
        lt::add_torrent_params parameters;
        parameters.ti = std::make_shared<lt::torrent_info>(lt::span<const char>(torrent.constData(), torrent.size()), lt::from_span);
        parameters.save_path = at(QStringLiteral("seed")).toStdString();
        hash = parameters.ti->info_hashes().v1;
        parameters.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed); // Ready at once.
        seeder->add_torrent(std::move(parameters));
    }
    [[nodiscard]] QUrl magnet() const
    {
        std::ostringstream text;
        text << "magnet:?xt=urn:btih:" << hash << "&dn=Film&x.pe=127.0.0.1:" << seeder->listen_port();
        return QUrl(QString::fromStdString(text.str()));
    }
    std::unique_ptr<TorrentEngine> open() { return std::make_unique<TorrentEngine>(http, [this] { return options; }, at(QStringLiteral("state"))); }
    static Transfer waitFor(TorrentEngine& engine, TransferState state)
    {
        Transfer last;
        const bool reached = QTest::qWaitFor([&] {
            last = engine.transfers().value(0);
            return last.state == state;
        }, 20000);
        EXPECT_TRUE(reached) << int(last.state) << ' ' << last.progress() << ' ' << last.error.toStdString();
        return last;
    }

    StubHttpClient http;
    TorrentOptions options;
    const QByteArray content = randomData(3000000);
    QByteArray torrent;
    lt::sha1_hash hash;
    std::unique_ptr<lt::session> seeder;
};

TEST_F(TorrentTest, AMagnetLinkIsDownloadedAndMoved)
{
    seed();
    const auto engine = open();
    ASSERT_TRUE(engine->add(magnet(), {}));
    EXPECT_FALSE(engine->add(magnet(), {})); // Already there.
    const auto transfer = waitFor(*engine, TransferState::Finished);
    EXPECT_EQ(transfer.name, QStringLiteral("Film"));
    EXPECT_EQ(transfer.path, at(QStringLiteral("done/Film")));
    EXPECT_EQ(readFile(at(QStringLiteral("done/Film/film.ogv"))), content);
    EXPECT_FALSE(QFile::exists(at(QStringLiteral("progress/Film"))));
    ASSERT_TRUE(engine->remove(transfer.id));
    EXPECT_TRUE(QFile::exists(at(QStringLiteral("done/Film/film.ogv"))));
    EXPECT_TRUE(engine->transfers().isEmpty());
}

TEST_F(TorrentTest, ACompleteTorrentIsSharedUntilTheChosenPart)
{
    options.seedPercent = 100;
    seed();
    auto engine = open();
    ASSERT_TRUE(engine->add(magnet(), {}));
    waitFor(*engine, TransferState::Seeding);
    engine->close();
    engine = open();
    ASSERT_TRUE(engine->resumeSession());
    waitFor(*engine, TransferState::Seeding); // Remembered.
    options.seedPercent = 0;
    waitFor(*engine, TransferState::Finished);
    engine->close();
    engine = open();
    EXPECT_EQ(engine->transfers().value(0).state, TransferState::Finished);
    EXPECT_EQ(engine->port(), 0); // Nothing to do: the network is not used.
}

TEST_F(TorrentTest, ATorrentFileWaitsForPeersAndIsRemembered)
{
    http.answer("https://a.org/film.torrent", torrent);
    http.answer("https://a.org/wrong.torrent", "<html>");
    auto engine = open();
    EXPECT_EQ(engine->add(QUrl(QStringLiteral("https://a.org/wrong.torrent")), {}).error().code, ErrorCode::Format);
    ASSERT_TRUE(engine->add(QUrl(QStringLiteral("https://a.org/film.torrent")), {}));
    const auto waiting = waitFor(*engine, TransferState::Waiting);
    EXPECT_EQ(waiting.size, content.size() + 13);
    ASSERT_TRUE(engine->pause(waiting.id));
    waitFor(*engine, TransferState::Paused);
    engine->close();
    EXPECT_EQ(engine->add(magnetLink(QString(40, u'a'), {}), {}).error().code, ErrorCode::Cancelled);
    engine = open();
    ASSERT_TRUE(engine->resumeSession());
    waitFor(*engine, TransferState::Paused);
    ASSERT_TRUE(engine->resume(waiting.id));
    waitFor(*engine, TransferState::Waiting);
    ASSERT_TRUE(engine->remove(waiting.id));
    EXPECT_TRUE(engine->transfers().isEmpty());
    EXPECT_TRUE(QDir(at(QStringLiteral("state"))).entryList({QStringLiteral("*.resume")}).isEmpty());
}

TEST_F(TorrentTest, NothingStartsWhenEverythingGoesThroughTor)
{
    options.allowed = false;
    const auto engine = open();
    EXPECT_EQ(engine->add(magnetLink(QString(40, u'a'), {}), {}).error().code, ErrorCode::Blocked);
    EXPECT_EQ(engine->port(), 0);
    options.allowed = true;
    EXPECT_EQ(engine->add(QUrl(QStringLiteral("magnet:?xt=nothing")), {}).error().code, ErrorCode::InvalidArgument);
}

// ---- eD2k ---------------------------------------------------------------------------------------------------

class Ed2kTest : public DirectoryTest
{
protected:
    void SetUp() override
    {
        DirectoryTest::SetUp();
        options.enabled = true;
        options.folder = at(QStringLiteral("dòne\\x"));
        options.incomplete = at(QStringLiteral("progress"));
        auto backend = std::make_unique<FakeEd2k>();
        state = backend->state;
        http.answer("https://upd.emule-security.org/nodes.dat", QByteArray(200, 'n'));
        engine = std::make_unique<Ed2kEngine>(std::move(backend), http, [this] { return options; },
                                              [this](std::stop_token) {
                                                  ++lists;
                                                  return QList<Ed2kServer>{{0x08080808, 4661, {}, {}}};
                                              },
                                              at(QStringLiteral("ed2k")));
        engine->setPollInterval(0ms);
    }

    StubHttpClient http;
    Ed2kOptions options;
    int lists{0};
    std::shared_ptr<FakeEd2k::State> state;
    std::unique_ptr<Ed2kEngine> engine;
    const QString hash = QString(32, u'a');
};

TEST_F(Ed2kTest, NothingStartsWithoutTheUser)
{
    options.enabled = false;
    EXPECT_TRUE(engine->resumeSession());
    EXPECT_EQ(engine->search({}, 1s, {}).error().code, ErrorCode::Unavailable);
    EXPECT_FALSE(engine->wasStarted());
    options.enabled = true;
    options.allowed = false;
    EXPECT_EQ(engine->connect().error().code, ErrorCode::Blocked);
    EXPECT_FALSE(engine->wasStarted());
    Ed2kEngine absent(nullptr, http, [this] { return options; }, {}, at(QStringLiteral("x")));
    EXPECT_EQ(absent.connect().error().code, ErrorCode::Unavailable);
}

TEST_F(Ed2kTest, TheConnectionPreparesTheEngine)
{
    ASSERT_TRUE(engine->connect());
    ASSERT_TRUE(engine->connect());
    EXPECT_EQ(lists, 1); // The servers are known the second time.
    EXPECT_TRUE(engine->status().connected);
    EXPECT_TRUE(engine->status().kadConnected);
    EXPECT_EQ(readFile(at(QStringLiteral("ed2k/nodes.dat")))->size(), 200);
    const QByteArray configuration = *readFile(at(QStringLiteral("ed2k/amule.conf")));
    EXPECT_TRUE(configuration.contains("\nIncomingDir=" + at(QStringLiteral("dÃ²ne\\\\x")).toUtf8() + '\n'));
    EXPECT_TRUE(configuration.contains("\nAcceptExternalConnections=0\n"));
    engine->disconnect();
    EXPECT_FALSE(engine->status().connected);
    engine->close();
    engine->close();
    EXPECT_EQ(state->stops, 1);
    EXPECT_EQ(engine->connect().error().code, ErrorCode::Cancelled);
}

TEST_F(Ed2kTest, KadGetsItsContactsWhenItIsEnabledAfterTheServers)
{
    options.kad = false;
    ASSERT_TRUE(engine->connect());
    EXPECT_FALSE(QFile::exists(at(QStringLiteral("ed2k/nodes.dat"))));
    options.kad = true;
    ASSERT_TRUE(engine->connect());
    EXPECT_EQ(readFile(at(QStringLiteral("ed2k/nodes.dat")))->size(), 200);
    EXPECT_TRUE(engine->status().kadConnected);
}

TEST_F(Ed2kTest, KadStartsAgainWhenItsContactsArriveLate)
{
    const auto known = std::exchange(http.state->answers, {}); // No Internet yet.
    ASSERT_TRUE(engine->connect());
    EXPECT_FALSE(QFile::exists(at(QStringLiteral("ed2k/nodes.dat"))));
    {
        const QMutexLocker lock(&state->mutex);
        state->status.kadConnected = false; // It runs, without contacts.
        state->networks.clear();
    }
    http.state->answers = known;
    ASSERT_TRUE(engine->connect());
    EXPECT_EQ(state->networks, (QList<QPair<bool, bool>>{{true, false}, {true, true}}));
    EXPECT_TRUE(engine->status().kadConnected);
}

TEST_F(Ed2kTest, SearchesUntilTheEnd)
{
    auto rare = makeResult("rare.pdf", "");
    rare.hash = QString(32, u'b');
    rare.size = 10;
    rare.seeders = 1;
    auto common = makeResult("common.pdf", "");
    common.hash = hash;
    common.size = 20;
    common.seeders = 90;
    state->results = {rare, common, common, makeResult("without hash", "")};
    SearchQuery query;
    query.text = QStringLiteral("x");
    query.network = QStringLiteral("kad");
    query.more = 2;
    const auto results = engine->search(query, 5s, {});
    ASSERT_TRUE(results) << errorOf(results);
    ASSERT_EQ(results->size(), 2);
    EXPECT_EQ(results->at(0).title, QStringLiteral("common.pdf")); // The most available first.
    EXPECT_EQ(linkText(results->at(0).url), QStringLiteral("ed2k://|file|common.pdf|20|%1|/").arg(hash));
    EXPECT_EQ(results->at(0).category, Category::Document);
    EXPECT_EQ(state->query.network, QStringLiteral("kad"));
    EXPECT_EQ(state->more, 2);
    EXPECT_EQ(state->closed, 1);
    std::stop_source stop;
    stop.request_stop();
    EXPECT_TRUE(engine->search(query, 5s, stop.get_token())); // Keeps what was found.
}

TEST_F(Ed2kTest, TransfersAreControlled)
{
    const QUrl link = ed2kLink(hash, QStringLiteral("a.pdf"), 100);
    ASSERT_TRUE(engine->add(link, {}));
    EXPECT_FALSE(engine->add(link, {}));
    EXPECT_FALSE(engine->add(QUrl(QStringLiteral("ed2k:|server|x")), {}));
    Transfer transfer;
    transfer.id = hash;
    transfer.protocol = Protocol::Ed2k;
    transfer.name = QStringLiteral("a.pdf");
    transfer.size = 100;
    transfer.done = 25;
    transfer.state = TransferState::Downloading;
    state->transfers = {transfer};
    ASSERT_EQ(engine->transfers().size(), 1);
    EXPECT_EQ(engine->transfers()[0].progress(), 0.25);
    EXPECT_EQ(engine->transfers()[0].id, QStringLiteral("ed2k:") + hash);
    EXPECT_TRUE(engine->pause(QStringLiteral("ed2k:") + hash));
    EXPECT_TRUE(engine->resume(QStringLiteral("ed2k:") + hash));
    EXPECT_TRUE(engine->remove(QStringLiteral("ed2k:") + hash));
    EXPECT_EQ(state->actions, (QStringList{QStringLiteral("pause ") + hash, QStringLiteral("resume ") + hash, QStringLiteral("remove ") + hash}));
    state->transfers[0].state = TransferState::Finished;
    EXPECT_EQ(engine->transfers()[0].path, options.folder + QStringLiteral("/a.pdf"));
}

// ---- Tor ----------------------------------------------------------------------------------------------------

class TorTest : public DirectoryTest
{
protected:
    void SetUp() override
    {
        DirectoryTest::SetUp();
        auto backend = std::make_unique<FakeTor>();
        state = backend->state;
        tor = std::make_unique<TorService>(std::move(backend), at(QStringLiteral("to \"r")));
    }
    std::shared_ptr<FakeTor::State> state;
    std::unique_ptr<TorService> tor;
};

TEST_F(TorTest, WaitsForTheConnection)
{
    EXPECT_FALSE(tor->state().running);
    state->progress = 40;
    state->step = 30;
    EXPECT_EQ(tor->port(), quint16{43210});
    EXPECT_EQ(tor->state().progress, 100);
    EXPECT_EQ(tor->state().summary, QStringLiteral("Step"));
    EXPECT_TRUE(state->configuration.contains("DataDirectory \"" + at(QStringLiteral("to \\\"r/data")).toUtf8() + '"'));
    EXPECT_TRUE(state->configuration.contains("SocksPort 127.0.0.1:auto"));
    EXPECT_TRUE(tor->renewCircuits());
    EXPECT_EQ(state->commands.last(), "SIGNAL NEWNYM");
}

TEST_F(TorTest, TwoProcessesDoNotShareTheirData)
{
    ASSERT_TRUE(tor->start());
    auto backend = std::make_unique<FakeTor>();
    const auto other = backend->state;
    TorService second(std::move(backend), at(QStringLiteral("to \"r")));
    ASSERT_TRUE(second.start());
    EXPECT_TRUE(other->configuration.contains("r-2/data"));
}

TEST_F(TorTest, GivesUpAndStops)
{
    state->progress = 10;
    tor->setPatience(250ms);
    EXPECT_EQ(tor->port().error().code, ErrorCode::Timeout);
    std::stop_source stop;
    stop.request_stop();
    EXPECT_EQ(tor->port(stop.get_token()).error().code, ErrorCode::Cancelled);
    tor->pause();
    EXPECT_FALSE(tor->state().running);
    ASSERT_TRUE(tor->start());
    EXPECT_EQ(state->commands.last(), "SETCONF DisableNetwork=0");
    tor->close();
    EXPECT_TRUE(state->joined);
    EXPECT_EQ(tor->port().error().code, ErrorCode::Cancelled);
    EXPECT_EQ(TorService(nullptr, at(QStringLiteral("x"))).port().error().code, ErrorCode::Unavailable);
}

// ---- Audio and video pages ----------------------------------------------------------------------------------

struct PageCase
{
    const char* name;
    const char* url;
    bool media;
    bool audio;
};
class MediaPage : public TestWithParam<PageCase>
{
};
TEST_P(MediaPage, IsRecognized)
{
    const QUrl url(QString::fromUtf8(GetParam().url));
    EXPECT_EQ(isMediaPage(url), GetParam().media);
    EXPECT_EQ(isAudioPage(url), GetParam().audio);
}
INSTANTIATE_TEST_SUITE_P(Pages, MediaPage,
                         Values(PageCase{"Youtube", "https://www.youtube.com/watch?v=abc", true, false}, PageCase{"YoutubeSearch", "https://www.youtube.com/results?search_query=a", false, false},
                                PageCase{"Arte", "https://www.arte.tv/fr/videos/012345-000-A/title/", true, false}, PageCase{"Peertube", "https://video.example.org/w/kkGMgK9ZtnKfYAgnEtQxbv", true, false},
                                PageCase{"Mixcloud", "https://www.mixcloud.com/user/mix/", true, true}, PageCase{"Http", "http://www.youtube.com/watch?v=abc", false, false},
                                PageCase{"Fake", "https://www.youtube.com.evil.org/watch?v=abc", false, false}, PageCase{"Web", "https://example.org/page", false, false}),
                         caseName<PageCase>);

class MediaTest : public DirectoryTest
{
protected:
    void SetUp() override
    {
        DirectoryTest::SetUp();
        options.folder = at(QStringLiteral("done"));
        options.incomplete = at(QStringLiteral("progress"));
        options.program = at(QStringLiteral("program"));
    }
    void open(const QByteArray& script)
    {
        ASSERT_TRUE(writeFile(options.program, "#!/bin/sh\necho \"$@\" > '" + at(QStringLiteral("arguments")).toUtf8() + "'\n" + script));
        QFile::setPermissions(options.program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        engine = std::make_unique<MediaEngine>([this] { return options; }, at(QStringLiteral("media.json")));
    }
    Transfer waitFor(TransferState state)
    {
        EXPECT_TRUE(QTest::qWaitFor([&] { return !engine->transfers().isEmpty() && engine->transfers()[0].state == state; }, 6000));
        return engine->transfers().value(0);
    }
    const QUrl page{QStringLiteral("https://www.mixcloud.com/user/mix/")};
    MediaOptions options;
    std::unique_ptr<MediaEngine> engine;
};

TEST_F(MediaTest, TheFinishedFileMovesToTheDownloads)
{
    open("echo journal > x.log; echo sound > 'A mix.mp3'\n");
    ASSERT_TRUE(engine->add(page, QStringLiteral("Mix")));
    const auto transfer = waitFor(TransferState::Finished);
    EXPECT_EQ(transfer.name, QStringLiteral("A mix.mp3"));
    EXPECT_EQ(transfer.protocol, Protocol::Media);
    EXPECT_EQ(*readFile(at(QStringLiteral("done/A mix.mp3"))), "sound\n");
    EXPECT_FALSE(QFileInfo::exists(at(QStringLiteral("done/x.log"))));
    EXPECT_TRUE(QDir(at(QStringLiteral("progress"))).isEmpty());
    const QByteArray arguments = *readFile(at(QStringLiteral("arguments")));
    EXPECT_TRUE(arguments.contains("-m audio -a mp3")) << arguments.toStdString();
    EXPECT_FALSE(arguments.contains(" -y")); // It would accept to install programs.
    EXPECT_TRUE(arguments.trimmed().endsWith("https://www.mixcloud.com/user/mix/"));
}

TEST_F(MediaTest, AFailureKeepsItsReason)
{
    open("echo 'start'; echo '✖ This video is protected (DRM)'; exit 1\n");
    ASSERT_TRUE(engine->add(page, {}));
    EXPECT_TRUE(waitFor(TransferState::Failed).error.contains(QStringLiteral("DRM")));
}

TEST_F(MediaTest, APauseStopsTheProgramAndTheQueueIsRemembered)
{
    open("test -e again && echo sound > a.mp3 && exit 0; touch again; sleep 60\n");
    ASSERT_TRUE(engine->add(page, {}));
    ASSERT_TRUE(QTest::qWaitFor([this] { return QFileInfo::exists(at(QStringLiteral("arguments"))); }, 4000));
    const QString id = engine->transfers()[0].id;
    QTest::qWait(200);
    ASSERT_TRUE(engine->pause(id));
    engine->close();
    engine = std::make_unique<MediaEngine>([this] { return options; }, at(QStringLiteral("media.json")));
    ASSERT_TRUE(engine->resumeSession());
    EXPECT_EQ(engine->transfers().value(0).state, TransferState::Paused);
    ASSERT_TRUE(engine->resume(id));
    waitFor(TransferState::Finished);
    ASSERT_TRUE(engine->remove(id));
    EXPECT_TRUE(QFileInfo::exists(at(QStringLiteral("done/a.mp3"))));
}

TEST_F(MediaTest, RefusesWhatItCannotDo)
{
    open("exit 0\n");
    EXPECT_EQ(engine->add(QUrl(QStringLiteral("https://example.org/")), {}).error().code, ErrorCode::InvalidArgument);
    options.allowed = false;
    EXPECT_EQ(engine->add(page, {}).error().code, ErrorCode::Blocked);
    options.allowed = true;
    options.program = at(QStringLiteral("absent"));
    EXPECT_EQ(engine->add(page, {}).error().code, ErrorCode::Unavailable);
}
