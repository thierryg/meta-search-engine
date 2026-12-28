/// @file DownloadEngine.h
/// Common interface of the engines that download files (Strategy pattern).
#pragma once

#include "core/Result.h"

#include <QList>
#include <QUrl>

namespace mse {

/// Protocol of a download.
/// The first three share the smoothing of the bandwidth.
enum class Protocol { Http, Torrent, Ed2k, Media };

enum class TransferState {
    Waiting,     ///< In the queue, or without anybody who has the file.
    Metadata,    ///< Reads the description of the torrent.
    Downloading,
    Paused,
    Checking,    ///< Verifies the data on the disk.
    Completing,  ///< Moves the file to the folder of the finished downloads.
    Seeding,     ///< Complete, and still sent to the others.
    Finished,
    Failed,
};

/// State of one download, for the display.
struct Transfer
{
    QString id; ///< Starts with the identifier of the protocol, such as "http:".
    Protocol protocol{Protocol::Http};
    QString name;
    TransferState state{TransferState::Waiting};
    qint64 size{-1}; ///< Unknown when negative.
    qint64 done{0};
    qint64 downloadSpeed{0}; ///< Bytes per second.
    qint64 uploadSpeed{0};
    int peers{-1};   ///< Computers that have the file. Unknown when negative.
    QString path;    ///< File or folder, when the download is complete.
    QString error;   ///< Reason of the state Failed.

    /// 0 to 1.
    [[nodiscard]] double progress() const
    {
        return isComplete() ? 1.0 : size > 0 ? std::min(1.0, double(done) / double(size)) : 0.0;
    }
    [[nodiscard]] bool isComplete() const { return state == TransferState::Seeding || state == TransferState::Finished; }
};

/// Identifier used at the start of Transfer::id.
[[nodiscard]] inline QString protocolId(Protocol protocol)
{
    return protocol == Protocol::Http ? QStringLiteral("http")
           : protocol == Protocol::Torrent ? QStringLiteral("torrent")
           : protocol == Protocol::Ed2k ? QStringLiteral("ed2k") : QStringLiteral("media");
}

/// Downloads the files of one protocol, in its own threads. Every method is thread-safe.
class DownloadEngine
{
public:
    DownloadEngine() = default;
    DownloadEngine(const DownloadEngine&) = delete;
    DownloadEngine& operator=(const DownloadEngine&) = delete;
    virtual ~DownloadEngine() = default;

    /// Continues the downloads of the previous session, when there are some.
    [[nodiscard]] virtual Status resumeSession() = 0;
    /// Adds a link. `name` is a proposal, for the links that do not contain one.
    [[nodiscard]] virtual Status add(const QUrl& link, const QString& name) = 0;
    [[nodiscard]] virtual QList<Transfer> transfers() = 0;
    [[nodiscard]] virtual Status pause(const QString& id) = 0;
    [[nodiscard]] virtual Status resume(const QString& id) = 0;
    /// Cancels a download and deletes its partial data. A complete file stays on the disk:
    /// only its entry disappears.
    [[nodiscard]] virtual Status remove(const QString& id) = 0;
    /// Saves everything and stops the threads.
    virtual void close() = 0;
};

} // namespace mse
