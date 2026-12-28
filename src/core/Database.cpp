#include "core/Database.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>

#include <sqlite3.h>

namespace mse {
namespace {

constexpr int kSchemaVersion = 2;

Error lastError(sqlite3* handle)
{
    return {ErrorCode::Io, QStringLiteral("Database: %1").arg(QString::fromUtf8(sqlite3_errmsg(handle)))};
}

/// The hash of the content when it is known: two links can lead to the same torrent.
QString torrentId(const TorrentLink& torrent)
{
    static const QRegularExpression hash(QStringLiteral("xt=urn:(bt[im]h:[0-9A-Za-z]+)"));
    const auto found = hash.match(torrent.magnet.query(QUrl::FullyDecoded));
    return found.hasMatch() ? found.captured(1).toLower() : torrent.link.toString(QUrl::FullyEncoded);
}

/// Prepared statement, finalized automatically.
class Statement
{
public:
    Statement(sqlite3* handle, const char* sql) : m_handle(handle)
    {
        sqlite3_prepare_v2(handle, sql, -1, &m_statement, nullptr);
    }
    ~Statement() { sqlite3_finalize(m_statement); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    Statement& bind(const QString& text)
    {
        const QByteArray utf8 = text.toUtf8();
        sqlite3_bind_text(m_statement, ++m_index, utf8.constData(), int(utf8.size()), SQLITE_TRANSIENT);
        return *this;
    }
    Statement& bind(qint64 number)
    {
        sqlite3_bind_int64(m_statement, ++m_index, number);
        return *this;
    }
    [[nodiscard]] bool next() { return m_statement && (m_code = sqlite3_step(m_statement)) == SQLITE_ROW; }
    /// Outcome, once next() returned false.
    [[nodiscard]] Status status() const
    {
        return m_code == SQLITE_DONE ? Status{} : std::unexpected(lastError(m_handle));
    }
    [[nodiscard]] Status run()
    {
        while (next()) {
        }
        return status();
    }
    [[nodiscard]] QString text(int column) const
    {
        return QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(m_statement, column)));
    }
    [[nodiscard]] qint64 number(int column) const { return sqlite3_column_int64(m_statement, column); }

private:
    sqlite3* m_handle;
    sqlite3_stmt* m_statement{nullptr};
    int m_index{0};
    int m_code{SQLITE_ERROR};
};

} // namespace

Result<std::unique_ptr<Database>> Database::open(const QString& path)
{
    const bool file = path != QLatin1String(":memory:");
    if (file && !QDir().mkpath(QFileInfo(path).absolutePath())) {
        return fail(ErrorCode::Io, QStringLiteral("The directory of %1 cannot be created").arg(path));
    }
    sqlite3* handle = nullptr;
    const int code = sqlite3_open(path.toUtf8().constData(), &handle);
    std::unique_ptr<Database> database(new Database(handle)); // Also closes it after an error.
    if (code != SQLITE_OK) {
        return std::unexpected(lastError(handle));
    }
    sqlite3_busy_timeout(handle, 3000);
    if (file) {
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
    qint64 version = 0;
    { // The statement keeps a read lock until its end, so it must not outlive this block.
        Statement statement(handle, "PRAGMA user_version");
        version = statement.next() ? statement.number(0) : 0;
    }
    if (version > kSchemaVersion) {
        return fail(ErrorCode::Format, QStringLiteral("The database was created by a newer version"));
    }
    if (version == kSchemaVersion) {
        return database;
    }
    if (const auto created = database->execute(
            "CREATE TABLE IF NOT EXISTS history(id INTEGER PRIMARY KEY, query TEXT NOT NULL UNIQUE,"
            " date INTEGER NOT NULL, results INTEGER NOT NULL);"
            "CREATE TABLE IF NOT EXISTS favorites(url TEXT PRIMARY KEY, title TEXT NOT NULL,"
            " source TEXT NOT NULL, date INTEGER NOT NULL);"
            "CREATE TABLE IF NOT EXISTS torrents(id TEXT PRIMARY KEY, link TEXT NOT NULL, magnet TEXT NOT NULL, title TEXT NOT NULL,"
            " source TEXT NOT NULL, size INTEGER NOT NULL, date INTEGER NOT NULL, downloaded INTEGER NOT NULL);"
            "PRAGMA user_version = 2;");
        !created) {
        return std::unexpected(created.error());
    }
    return database;
}

Database::~Database()
{
    sqlite3_close_v2(m_handle);
}

Status Database::execute(const char* sql) const
{
    if (sqlite3_exec(m_handle, sql, nullptr, nullptr, nullptr) != SQLITE_OK) {
        return std::unexpected(lastError(m_handle));
    }
    return {};
}

Status Database::addSearch(const SearchQuery& query, int results)
{
    Statement statement(m_handle, "INSERT INTO history(query, date, results) VALUES(?, ?, ?) ON CONFLICT(query)"
                                  " DO UPDATE SET date = excluded.date, results = excluded.results");
    return statement.bind(QString::fromUtf8(QJsonDocument(query.toJson()).toJson(QJsonDocument::Compact)))
        .bind(QDateTime::currentMSecsSinceEpoch()).bind(qint64{results}).run();
}

Result<QList<HistoryEntry>> Database::history(int limit) const
{
    Statement statement(m_handle, "SELECT id, query, date, results FROM history ORDER BY date DESC, id DESC LIMIT ?");
    statement.bind(qint64{limit});
    QList<HistoryEntry> entries;
    while (statement.next()) {
        entries.append({statement.number(0),
                        SearchQuery::fromJson(QJsonDocument::fromJson(statement.text(1).toUtf8()).object()),
                        QDateTime::fromMSecsSinceEpoch(statement.number(2)), int(statement.number(3))});
    }
    if (const auto status = statement.status(); !status) {
        return std::unexpected(status.error());
    }
    return entries;
}

Status Database::clearHistory()
{
    return execute("DELETE FROM history; DELETE FROM torrents; VACUUM;"); // VACUUM erases the content from the file too.
}

Status Database::deleteHistory(const QList<qint64>& ids)
{
    QByteArrayList numbers;
    for (const auto id : ids) {
        numbers.append(QByteArray::number(id));
    }
    // Without secure_delete, the text of the searches would stay in the file.
    return ids.isEmpty() ? Status{} : execute("PRAGMA secure_delete=ON; DELETE FROM history WHERE id IN (" + numbers.join(',') + ");");
}

Status Database::deleteHistoryBefore(const QDateTime& date)
{
    Statement statement(m_handle, "DELETE FROM history WHERE date < ?");
    if (const auto done = statement.bind(date.toMSecsSinceEpoch()).run(); !done) {
        return done;
    }
    Statement links(m_handle, "DELETE FROM torrents WHERE date < ? AND downloaded = 0");
    return links.bind(date.toMSecsSinceEpoch()).run();
}

Status Database::addTorrents(const QList<TorrentLink>& links)
{
    if (links.isEmpty()) {
        return {};
    }
    // One transaction: hundreds of links would else be written one by one on the disk.
    if (const auto begun = execute("BEGIN"); !begun) {
        return begun;
    }
    Status done;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto each : links) {
        if (each.magnet.isEmpty()) {
            Statement known(m_handle, "SELECT magnet FROM torrents WHERE link = ?");
            known.bind(each.link.toString(QUrl::FullyEncoded));
            each.magnet = known.next() ? QUrl(known.text(0)) : QUrl();
        }
        // A pasted link has no source and no size: the known ones stay.
        Statement statement(m_handle, "INSERT INTO torrents(id, link, magnet, title, source, size, date, downloaded) VALUES(?, ?, ?, ?, ?, ?, ?, ?) ON CONFLICT(id)"
                                      " DO UPDATE SET magnet = CASE excluded.magnet WHEN '' THEN magnet ELSE excluded.magnet END,"
                                      " title = CASE excluded.title WHEN '' THEN title ELSE excluded.title END,"
                                      " source = CASE excluded.source WHEN '' THEN source ELSE excluded.source END,"
                                      " size = max(size, excluded.size), date = excluded.date, downloaded = max(downloaded, excluded.downloaded)");
        done = statement.bind(torrentId(each)).bind(each.link.toString(QUrl::FullyEncoded)).bind(each.magnet.toString(QUrl::FullyEncoded)).bind(each.title).bind(each.source)
                   .bind(each.size).bind(now).bind(qint64{each.downloaded}).run();
        if (!done) {
            static_cast<void>(execute("ROLLBACK"));
            return done;
        }
    }
    return execute("COMMIT");
}

Result<QList<TorrentLink>> Database::torrents(int limit) const
{
    Statement statement(m_handle, "SELECT link, magnet, title, source, size, date, downloaded FROM torrents ORDER BY date DESC, rowid LIMIT ?");
    statement.bind(qint64{limit});
    QList<TorrentLink> links;
    while (statement.next()) {
        links.append({QUrl(statement.text(0)), QUrl(statement.text(1)), statement.text(2), statement.text(3), statement.number(4),
                      QDateTime::fromMSecsSinceEpoch(statement.number(5)), statement.number(6) != 0});
    }
    if (const auto status = statement.status(); !status) {
        return std::unexpected(status.error());
    }
    return links;
}

Status Database::deleteTorrents(const QList<QUrl>& links)
{
    if (const auto ready = execute("PRAGMA secure_delete=ON; BEGIN"); !ready) {
        return ready;
    }
    for (const auto& link : links) {
        Statement statement(m_handle, "DELETE FROM torrents WHERE link = ?");
        if (const auto done = statement.bind(link.toString(QUrl::FullyEncoded)).run(); !done) {
            static_cast<void>(execute("ROLLBACK"));
            return done;
        }
    }
    return execute("COMMIT");
}

Status Database::addFavorite(const SearchResult& result)
{
    Statement statement(m_handle, "INSERT OR REPLACE INTO favorites(url, title, source, date) VALUES(?, ?, ?, ?)");
    return statement.bind(result.url.toString(QUrl::FullyEncoded)).bind(result.title).bind(result.sourceName)
        .bind(QDateTime::currentMSecsSinceEpoch()).run();
}

Status Database::removeFavorite(const QUrl& url)
{
    Statement statement(m_handle, "DELETE FROM favorites WHERE url = ?");
    return statement.bind(url.toString(QUrl::FullyEncoded)).run();
}

Result<QList<Favorite>> Database::favorites() const
{
    Statement statement(m_handle, "SELECT url, title, source, date FROM favorites ORDER BY date DESC");
    QList<Favorite> entries;
    while (statement.next()) {
        entries.append({QUrl(statement.text(0)), statement.text(1), statement.text(2),
                        QDateTime::fromMSecsSinceEpoch(statement.number(3))});
    }
    if (const auto status = statement.status(); !status) {
        return std::unexpected(status.error());
    }
    return entries;
}

} // namespace mse
