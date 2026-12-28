/// @file Database.h
/// History of the searches and favorites, in SQLite.
#pragma once

#include "core/Result.h"
#include "core/Types.h"

#include <memory>

struct sqlite3;

namespace mse {

struct HistoryEntry
{
    qint64 id{0};
    SearchQuery query;
    QDateTime date;
    int results{0};
};

struct Favorite
{
    QUrl url;
    QString title;
    QString source;
    QDateTime date;
};

/// Torrent that a search found, or that the user downloaded.
struct TorrentLink
{
    QUrl link;   ///< Torrent file, or magnet link.
    QUrl magnet; ///< Works without the site. Empty when the source gives no hash.
    QString title;
    QString source;
    qint64 size{-1};
    QDateTime date;
    bool downloaded{false};
};

/// Not thread-safe: it belongs to the thread that opened it.
class Database
{
public:
    /// Opens or creates the file. ":memory:" creates a temporary database.
    [[nodiscard]] static Result<std::unique_ptr<Database>> open(const QString& path);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    /// Records a search. The same text searched again moves to the top.
    [[nodiscard]] Status addSearch(const SearchQuery& query, int results);
    [[nodiscard]] Result<QList<HistoryEntry>> history(int limit = 200) const;
    /// Deletes the searches and the links of the torrents.
    [[nodiscard]] Status clearHistory();
    [[nodiscard]] Status deleteHistory(const QList<qint64>& ids);
    /// The links that were never downloaded have the same limit of time.
    [[nodiscard]] Status deleteHistoryBefore(const QDateTime& date);

    /// Keeps the links. A torrent found again moves to the top, and stays "downloaded".
    [[nodiscard]] Status addTorrents(const QList<TorrentLink>& links);
    [[nodiscard]] Result<QList<TorrentLink>> torrents(int limit = 5000) const;
    [[nodiscard]] Status deleteTorrents(const QList<QUrl>& links);

    [[nodiscard]] Status addFavorite(const SearchResult& result);
    [[nodiscard]] Status removeFavorite(const QUrl& url);
    [[nodiscard]] Result<QList<Favorite>> favorites() const;

private:
    explicit Database(sqlite3* handle) : m_handle(handle) {}
    [[nodiscard]] Status execute(const char* sql) const;

    sqlite3* m_handle;
};

} // namespace mse
