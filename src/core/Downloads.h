/// @file Downloads.h
/// Every download of the program, whatever its protocol (Facade pattern).
#pragma once

#include "core/Database.h"
#include "core/Ed2kEngine.h"
#include "core/HttpDownloader.h"
#include "core/MediaEngine.h"
#include "core/TorrentEngine.h"

#include <QLockFile>

namespace mse {

/// Chooses the engine of each link and merges the lists. Only one process can download in a
/// data directory. Thread-safe, except the constructor and the destructor.
class Downloads
{
public:
    Downloads(std::unique_ptr<HttpDownloader> files, std::unique_ptr<TorrentEngine> torrents, std::unique_ptr<Ed2kEngine> ed2k,
              std::unique_ptr<MediaEngine> media, const QString& directory);
    ~Downloads();
    Downloads(const Downloads&) = delete;
    Downloads& operator=(const Downloads&) = delete;

    /// Link that an engine can download, or an empty address when the result is only a page.
    [[nodiscard]] static QUrl linkOf(const SearchResult& result);
    /// Link to keep of a torrent, or nothing for the other results.
    [[nodiscard]] static std::optional<TorrentLink> torrentOf(const SearchResult& result);
    /// True for the networks that show the address of the computer to the other users.
    [[nodiscard]] static bool isPeerToPeer(const QUrl& link);

    /// Continues the downloads of the previous session. Slow.
    [[nodiscard]] Status resumeSession();
    /// Adds a magnet link, an eD2k link, or the address of a torrent or of a file. Slow.
    [[nodiscard]] Status add(const QUrl& link, const QString& name = {});
    [[nodiscard]] QList<Transfer> transfers();
    [[nodiscard]] Status pause(const QString& id);
    [[nodiscard]] Status resume(const QString& id);
    /// Cancels a download, or forgets a complete one without deleting its file.
    [[nodiscard]] Status remove(const QString& id);
    /// Connects to the eD2k and Kad networks. Slow.
    [[nodiscard]] Status connectEd2k(std::stop_token stop = {});

    [[nodiscard]] TorrentEngine& torrents() { return *m_torrents; }
    [[nodiscard]] Ed2kEngine& ed2k() { return *m_ed2k; }
    void applyOptions();
    /// Smoothing of the bandwidth. Disabled, it uses no resource.
    void setSmoothing(const SmoothingOptions& download, const SmoothingOptions& upload);
    void close();

private:
    /// Body of the thread that adapts the speeds every second.
    void smooth(const std::stop_token& stop);
    /// Makes this process the only one that downloads.
    [[nodiscard]] Status acquire();
    [[nodiscard]] DownloadEngine* engineOf(const QString& id) const;

    std::unique_ptr<HttpDownloader> m_files;
    std::unique_ptr<TorrentEngine> m_torrents;
    std::unique_ptr<Ed2kEngine> m_ed2k;
    std::unique_ptr<MediaEngine> m_media;
    QMutex m_mutex; ///< Protects m_lock.
    QLockFile m_lock;
    SmoothingOptions m_smoothDownload; ///< Read by the thread, which stops before a change.
    SmoothingOptions m_smoothUpload;
    std::jthread m_smoothing;
};

} // namespace mse
