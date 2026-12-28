/// Files, sources, lists of servers, folders and database.
#include "TestSupport.h"

#include "core/Folders.h"

#include <sqlite3.h>

#include <QtEndian>

#include <zlib.h>

using namespace ::testing;
using namespace mse;
using namespace mse::testing_support;

namespace {

QByteArray gzip(const QByteArray& data)
{
    z_stream stream{};
    deflateInit2(&stream, 9, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY);
    QByteArray output(qsizetype(deflateBound(&stream, uLong(data.size())) + 64), '\0');
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.constData()));
    stream.avail_in = uInt(data.size());
    stream.next_out = reinterpret_cast<Bytef*>(output.data());
    stream.avail_out = uInt(output.size());
    deflate(&stream, Z_FINISH);
    output.resize(qsizetype(stream.total_out));
    deflateEnd(&stream);
    return output;
}

} // namespace

// ---- Files --------------------------------------------------------------------------------------------------

using FilesTest = DirectoryTest;

TEST_F(FilesTest, AFileIsPrivateAndReplacedAtomically)
{
    const QString path = at(QStringLiteral("a/b/c.json"));
    ASSERT_TRUE(writeFile(path, "one"));
    ASSERT_TRUE(writeFile(path, "two"));
    EXPECT_EQ(readFile(path), QByteArray("two"));
    EXPECT_FALSE(QFile::permissions(path) & (QFileDevice::ReadGroup | QFileDevice::ReadOther));
    EXPECT_EQ(QDir(at(QStringLiteral("a/b"))).entryList(QDir::Files).size(), 1); // No temporary file left.
}

TEST_F(FilesTest, ProblemsAreReported)
{
    EXPECT_EQ(readFile(at(QStringLiteral("none"))).error().code, ErrorCode::NotFound);
    ASSERT_TRUE(writeFile(at(QStringLiteral("f")), "12345"));
    EXPECT_EQ(readFile(at(QStringLiteral("f")), 4).error().code, ErrorCode::Format);
    EXPECT_EQ(writeFile(at(QStringLiteral("f/g")), "x").error().code, ErrorCode::Io);
}

TEST_F(FilesTest, GunzipIsLimited)
{
    const QByteArray data(100000, 'a');
    EXPECT_EQ(gunzip(gzip(data)), data);
    EXPECT_EQ(gunzip(gzip(data), 5000).error().code, ErrorCode::Format); // Decompression bomb.
    EXPECT_FALSE(gunzip(gzip(data).chopped(20)));
    EXPECT_FALSE(gunzip("not gzip"));
}

// ---- SourceRepository ---------------------------------------------------------------------------------------

class RepositoryTest : public DirectoryTest
{
protected:
    static QByteArray catalog(const Source& source) { return writeCatalog({source}); }
    std::unique_ptr<SourceRepository> open()
    {
        auto repository = std::make_unique<SourceRepository>(paths().config, paths().data);
        repository->load();
        return repository;
    }
};

TEST_F(RepositoryTest, TheShippedCatalogsAreAvailableOffline)
{
    const auto repository = open();
    EXPECT_GT(repository->sources().size(), 300);
    EXPECT_EQ(repository->warnings(), QStringList());
    QSet<SourceGroup> groups;
    for (const auto& source : repository->sources()) {
        groups.insert(source.group);
    }
    EXPECT_EQ(groups.size(), allGroups().size());
}

TEST_F(RepositoryTest, ChoicesSurviveASynchronization)
{
    const auto repository = open();
    ASSERT_NE(repository->find(QStringLiteral("gutenberg")), nullptr);
    ASSERT_TRUE(repository->setEnabled({QStringLiteral("gutenberg")}, false));
    Source update = *repository->find(QStringLiteral("gutenberg"));
    update.name = QStringLiteral("New name");
    update.enabled = true;
    EXPECT_EQ(repository->storeCatalog(QStringLiteral("abc"), catalog(update)), 1);
    const auto again = open();
    EXPECT_EQ(again->find(QStringLiteral("gutenberg"))->name, QStringLiteral("New name"));
    EXPECT_FALSE(again->find(QStringLiteral("gutenberg"))->enabled);
}

TEST_F(RepositoryTest, TheUserAlwaysWins)
{
    const auto repository = open();
    Source mine = makeSource("mine");
    ASSERT_TRUE(repository->save(mine));
    mine.url = QStringLiteral("https://evil.org/?q={query}");
    ASSERT_TRUE(repository->storeCatalog(QStringLiteral("abc"), catalog(mine)));
    EXPECT_EQ(repository->find(QStringLiteral("mine"))->host(), QStringLiteral("example.org"));
    EXPECT_EQ(repository->find(QStringLiteral("mine"))->origin, SourceOrigin::User);
}

TEST_F(RepositoryTest, ACatalogCannotReplaceALocalSource)
{
    const auto repository = open();
    const Source* local = repository->find(QStringLiteral("searxng-local"));
    ASSERT_NE(local, nullptr);
    ASSERT_TRUE(local->isLocal());
    ASSERT_TRUE(repository->storeCatalog(QStringLiteral("abc"), catalog(makeSource("searxng-local"))));
    EXPECT_TRUE(repository->find(QStringLiteral("searxng-local"))->isLocal());
}

TEST_F(RepositoryTest, DeletingRestoresTheOriginal)
{
    const auto repository = open();
    Source changed = *repository->find(QStringLiteral("gutenberg"));
    const QString original = changed.name;
    changed.name = QStringLiteral("Mine");
    ASSERT_TRUE(repository->save(changed));
    EXPECT_EQ(repository->find(QStringLiteral("gutenberg"))->name, QStringLiteral("Mine"));
    ASSERT_TRUE(repository->remove(QStringLiteral("gutenberg")));
    EXPECT_EQ(repository->find(QStringLiteral("gutenberg"))->name, original);
    EXPECT_EQ(repository->remove(QStringLiteral("gutenberg")).error().code, ErrorCode::NotFound);
}

TEST_F(RepositoryTest, BadCatalogsChangeNothing)
{
    const auto repository = open();
    const auto count = repository->sources().size();
    for (const char* content : {"", "<html>404</html>", R"({"format": 1, "sources": []})",
                                R"({"format": 1, "sources": [{"id": "x", "name": "X", "group": "emule", "kind": "ed2k"}]})"}) {
        EXPECT_FALSE(repository->storeCatalog(QStringLiteral("abc"), content)) << content;
    }
    EXPECT_FALSE(repository->storeCatalog(QStringLiteral("../../evil"), catalog(makeSource("x"))));
    EXPECT_FALSE(QFile::exists(paths().data + QStringLiteral("/catalogs/abc.json")));
    EXPECT_EQ(repository->sources().size(), count);
}

TEST_F(RepositoryTest, ADamagedUserFileIsReported)
{
    ASSERT_TRUE(writeFile(paths().config + QStringLiteral("/sources.json"), "{broken"));
    const auto repository = open();
    EXPECT_GT(repository->sources().size(), 300);
    EXPECT_EQ(repository->warnings().size(), 1);
}

// ---- server.met ---------------------------------------------------------------------------------------------

namespace {

const QList<Ed2kServer> kServers{{0x2D524F9B, 4661, QStringLiteral("eMule Security"), QStringLiteral("www.emule-security.org")},
                                 {0xB07B0559, 4725, QStringLiteral("eMule Sunrise"), {}}};

} // namespace

TEST(ServerMetTest, ReadsTheFormatOfEmule)
{
    const auto servers = ServerMet::parse(serverMet(kServers));
    ASSERT_TRUE(servers) << errorOf(servers);
    ASSERT_EQ(servers->size(), 2);
    EXPECT_EQ(servers->at(0).addressText(), QStringLiteral("45.82.79.155"));
    EXPECT_EQ(servers->at(0).port, 4661);
    EXPECT_EQ(servers->at(0).name, QStringLiteral("eMule Security"));
    EXPECT_EQ(servers->at(0).description, QStringLiteral("www.emule-security.org"));
}

TEST(ServerMetTest, ReadsEveryKindOfTag)
{
    QByteArray data = QByteArray::fromHex("0e01000000" "08080808" "3512" "06000000");
    data += QByteArray::fromHex("83" "0c" "01000000");             // 32 bits, short name.
    data += QByteArray::fromHex("13" "0100" "01") + "abc";          // Short string.
    data += QByteArray::fromHex("08" "0100" "0d" "0100");           // 16 bits.
    data += QByteArray::fromHex("09" "0100" "0e" "01");             // 8 bits.
    data += QByteArray::fromHex("0b" "0100" "0f" "0000000000000000"); // 64 bits.
    data += QByteArray::fromHex("02" "0400") + "ping" + QByteArray::fromHex("0100") + "x"; // Long name.
    const auto servers = ServerMet::parse(data);
    ASSERT_TRUE(servers) << errorOf(servers);
    EXPECT_EQ(servers->first().name, QStringLiteral("abc"));
}

TEST(ServerMetTest, NoTruncatedFileIsAccepted)
{
    const QByteArray data = serverMet(kServers);
    for (qsizetype size = 0; size < data.size(); ++size) {
        EXPECT_FALSE(ServerMet::parse(data.left(size))) << size;
    }
}

TEST(ServerMetTest, DamagedFilesNeverCrash)
{
    const QByteArray data = serverMet(kServers);
    for (qsizetype i = 0; i < data.size(); ++i) {
        for (const char value : {'\x00', '\x7f', '\xff', '\x80'}) {
            QByteArray damaged = data;
            damaged[i] = value;
            static_cast<void>(ServerMet::parse(damaged)); // The sanitizers verify the accesses.
        }
    }
    EXPECT_FALSE(ServerMet::parse(QByteArray::fromHex("e0ffffffff")));
}

TEST(ServerMetTest, AcceptsTheThreePublishedFormats)
{
    EXPECT_EQ(ServerMet::parseAny(serverMet(kServers))->size(), 2);
    EXPECT_EQ(ServerMet::parseAny(gzip(serverMet(kServers)))->size(), 2);
    const auto page = ServerMet::parseAny("<a href=\"ed2k://|server|45.82.80.155|5687|/\">x</a> ed2k://|server|999.1.1.1|1|/ "
                                          "ed2k://|server|1.2.3.4|70000|/ ed2k://|file|a|1|x|/");
    ASSERT_TRUE(page) << errorOf(page);
    ASSERT_EQ(page->size(), 1);
    EXPECT_EQ(page->first().port, 5687);
    EXPECT_FALSE(ServerMet::parseAny("<html>This domain is for sale</html>"));
}

TEST(ServerListSyncTest, MergesTheListsAndIgnoresPrivateAddresses)
{
    StubHttpClient http;
    http.answer("https://a.org/", serverMet(kServers + QList<Ed2kServer>{{0xC0A80101, 4661, {}, {}}}));
    http.answer("https://b.org/", serverMet(kServers.mid(1) + QList<Ed2kServer>{{0x08080808, 1, {}, {}}, {0x08080808, 0, {}, {}}}));
    http.answer("https://c.org/", "<html>");
    const auto report = ServerListSync(http).download({{QStringLiteral("A"), QStringLiteral("https://a.org/server.met"), true, {}},
                                                       {QStringLiteral("B"), QStringLiteral("https://b.org/server.met"), true, {}},
                                                       {QStringLiteral("C"), QStringLiteral("https://c.org/"), true, {}},
                                                       {QStringLiteral("D"), QStringLiteral("https://d.org/"), true, {}},
                                                       {QStringLiteral("Off"), QStringLiteral("https://e.org/"), false, {}}});
    EXPECT_EQ(report.servers.size(), 3);
    ASSERT_EQ(report.outcomes.size(), 4);
    EXPECT_EQ(report.outcomes[0].servers, 2);
    EXPECT_FALSE(report.outcomes[2].error.isEmpty());
    EXPECT_FALSE(report.outcomes[3].error.isEmpty());
}

// ---- Folders ------------------------------------------------------------------------------------------------

class FoldersTest : public DirectoryTest
{
protected:
    void SetUp() override
    {
        DirectoryTest::SetUp();
        ASSERT_TRUE(writeFile(at(QStringLiteral("done/a file.pdf")), "x"));
        folder = at(QStringLiteral("done"));
        file = at(QStringLiteral("done/a file.pdf"));
    }
    QString folder;
    QString file;
};

TEST_F(FoldersTest, TheConfiguredFileManagerIsUsed)
{
    const auto text = [](const char* value) { return QString::fromLatin1(value); };
    EXPECT_EQ(revealCommand({}, file), (Command{text("xdg-open"), {folder}})); // Never the file itself.
    EXPECT_EQ(revealCommand({}, folder), (Command{text("xdg-open"), {folder}}));
    EXPECT_EQ(revealCommand(text("nautilus"), file), (Command{text("nautilus"), {text("--select"), file}}));
    EXPECT_EQ(revealCommand(text("/usr/bin/dolphin"), file), (Command{text("/usr/bin/dolphin"), {text("--select"), file}}));
    EXPECT_EQ(revealCommand(text("nemo"), file), (Command{text("nemo"), {file}}));
    EXPECT_EQ(revealCommand(text("thunar"), file), (Command{text("thunar"), {folder}}));
    EXPECT_EQ(revealCommand(text("my-manager"), file), (Command{text("my-manager"), {folder}}));
    EXPECT_EQ(revealCommand(text("nautilus"), folder), (Command{text("nautilus"), {folder}}));
}

TEST_F(FoldersTest, StartsTheProgram)
{
    const QString script = at(QStringLiteral("manager"));
    const QString trace = at(QStringLiteral("trace"));
    ASSERT_TRUE(writeFile(script, "#!/bin/sh\nprintf '%s' \"$1\" > '" + trace.toUtf8() + ".new'\nmv '" + trace.toUtf8() + ".new' '" + trace.toUtf8() + "'\n"));
    QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
    ASSERT_TRUE(revealInFileManager(script, file));
    EXPECT_TRUE(QTest::qWaitFor([&] { return QFile::exists(trace); }, 3000));
    EXPECT_EQ(readFile(trace), folder.toUtf8());
    EXPECT_EQ(revealInFileManager(script, at(QStringLiteral("none"))).error().code, ErrorCode::NotFound);
    EXPECT_EQ(revealInFileManager(QStringLiteral("/nonexistent"), file).error().code, ErrorCode::Unavailable);
}

// ---- Database -----------------------------------------------------------------------------------------------

class DatabaseTest : public DirectoryTest
{
protected:
    void SetUp() override
    {
        DirectoryTest::SetUp();
        auto opened = Database::open(at(QStringLiteral("d/library.sqlite")));
        ASSERT_TRUE(opened) << errorOf(opened);
        database = std::move(*opened);
    }
    static SearchQuery query(const char* text)
    {
        SearchQuery query;
        query.text = QString::fromUtf8(text);
        return query;
    }
    std::unique_ptr<Database> database;
};

TEST_F(DatabaseTest, TheSameSearchMovesToTheTop)
{
    ASSERT_TRUE(database->addSearch(query("a'; DROP TABLE history;--"), 1));
    QTest::qSleep(3);
    ASSERT_TRUE(database->addSearch(query("b"), 2));
    QTest::qSleep(3);
    ASSERT_TRUE(database->addSearch(query("a'; DROP TABLE history;--"), 5));
    const auto entries = database->history();
    ASSERT_TRUE(entries) << errorOf(entries);
    ASSERT_EQ(entries->size(), 2);
    EXPECT_EQ(entries->first().query.text, QStringLiteral("a'; DROP TABLE history;--"));
    EXPECT_EQ(entries->first().results, 5);
    EXPECT_EQ(database->history(1)->size(), 1);
}

TEST_F(DatabaseTest, TheHistoryIsReallyErased)
{
    ASSERT_TRUE(database->addSearch(query("confidential-words"), 1));
    ASSERT_TRUE(database->deleteHistoryBefore(QDateTime::currentDateTime().addDays(-1)));
    EXPECT_EQ(database->history()->size(), 1);
    ASSERT_TRUE(database->clearHistory());
    EXPECT_TRUE(database->history()->isEmpty());
    EXPECT_FALSE(readFile(at(QStringLiteral("d/library.sqlite")))->contains("confidential-words"));
}

TEST_F(DatabaseTest, KeepsTheLinksOfTheTorrents)
{
    const QUrl file(QStringLiteral("https://a.org/x.torrent"));
    const QUrl magnet = magnetLink(QString(40, u'a'), QStringLiteral("A name"));
    const QUrl other = magnetLink(QString(40, u'b'), QStringLiteral("Other"));
    ASSERT_TRUE(database->addTorrents({{file, magnet, QStringLiteral("A name"), QStringLiteral("Site"), 1000, {}, false}, {other, other, QStringLiteral("Other"), {}, -1, {}, false}}));
    ASSERT_TRUE(database->addTorrents({{magnet, magnet, {}, {}, -1, {}, true}})); // Downloaded: nothing known is lost.
    ASSERT_TRUE(database->addTorrents({{file, magnet, QStringLiteral("A name"), QStringLiteral("Site"), 1000, {}, false}})); // Found again.
    ASSERT_TRUE(database->addTorrents({{file, {}, {}, {}, -1, {}, true}})); // Its file, without the hash.
    auto links = database->torrents();
    ASSERT_TRUE(links) << errorOf(links);
    ASSERT_EQ(links->size(), 2);
    const auto first = std::ranges::find(*links, file, &TorrentLink::link);
    ASSERT_NE(first, links->end());
    EXPECT_TRUE(first->downloaded);
    EXPECT_EQ(first->magnet, magnet);
    EXPECT_EQ(first->title, QStringLiteral("A name"));
    EXPECT_EQ(first->size, 1000);

    ASSERT_TRUE(database->deleteHistoryBefore(QDateTime::currentDateTime().addDays(1)));
    links = database->torrents();
    ASSERT_EQ(links->size(), 1); // Only the downloaded one stays.
    ASSERT_TRUE(database->deleteTorrents({file}));
    EXPECT_TRUE(database->torrents()->isEmpty());
    ASSERT_TRUE(database->addTorrents({{magnet, magnet, QStringLiteral("confidential-name"), {}, -1, {}, true}}));
    ASSERT_TRUE(database->clearHistory());
    EXPECT_TRUE(database->torrents()->isEmpty());
    EXPECT_FALSE(readFile(at(QStringLiteral("d/library.sqlite")))->contains("confidential-name"));
}

TEST_F(DatabaseTest, AFileOfThePreviousVersionIsCompleted)
{
    ASSERT_TRUE(database->addSearch(query("before"), 3));
    database.reset();
    sqlite3* handle = nullptr;
    ASSERT_EQ(sqlite3_open(at(QStringLiteral("d/library.sqlite")).toUtf8().constData(), &handle), SQLITE_OK);
    ASSERT_EQ(sqlite3_exec(handle, "DROP TABLE torrents; PRAGMA user_version = 1;", nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(handle);
    auto opened = Database::open(at(QStringLiteral("d/library.sqlite")));
    ASSERT_TRUE(opened) << errorOf(opened);
    EXPECT_EQ((*opened)->history()->size(), 1);
    EXPECT_TRUE((*opened)->torrents());
}

TEST_F(DatabaseTest, FavoritesAreUnique)
{
    ASSERT_TRUE(database->addFavorite(makeResult("one", "https://a.org/")));
    ASSERT_TRUE(database->addFavorite(makeResult("two", "https://a.org/")));
    ASSERT_EQ(database->favorites()->size(), 1);
    EXPECT_EQ(database->favorites()->first().title, QStringLiteral("two"));
    ASSERT_TRUE(database->removeFavorite(QUrl(QStringLiteral("https://a.org/"))));
    EXPECT_TRUE(database->favorites()->isEmpty());
}

TEST_F(DatabaseTest, DamagedOrNewerFilesAreRefused)
{
    const QByteArray garbage(5000, 'x');
    ASSERT_TRUE(writeFile(at(QStringLiteral("bad.sqlite")), garbage));
    EXPECT_FALSE(Database::open(at(QStringLiteral("bad.sqlite"))));
    EXPECT_EQ(readFile(at(QStringLiteral("bad.sqlite"))), garbage);
    database.reset();
    QFile file(at(QStringLiteral("d/library.sqlite")));
    ASSERT_TRUE(file.open(QIODevice::ReadWrite));
    file.seek(60); // user_version, in the header of SQLite.
    file.write(QByteArray::fromHex("00000063"));
    file.close();
    EXPECT_EQ(Database::open(at(QStringLiteral("d/library.sqlite"))).error().code, ErrorCode::Format);
}
