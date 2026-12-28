/// @file TorrentEngine.h
/// BitTorrent client, built on libtorrent-rasterbar.
#pragma once

#include "core/DownloadEngine.h"
#include "core/Http.h"

#include <QMutex>

#include <memory>

namespace mse {

struct TorrentOptions
{
    bool allowed{true};      ///< False when everything must go through Tor, which cannot carry this traffic.
    QString folder;          ///< Finished downloads.
    QString incomplete;      ///< Downloads in progress.
    int port{0};             ///< 0 lets the system choose.
    int maxDownload{0};      ///< KiB per second; 0 for no limit.
    int maxUpload{0};        ///< KiB per second; 0 for no limit.
    int parallel{3};         ///< Torrents downloaded at the same time.
    int seedPercent{100};    ///< Sends this share of the size to the others, then stops.
    int seedMinutes{0};      ///< Stops to send after this time; 0 for no limit.
    bool dht{true};          ///< Ways to find peers without a tracker.
    bool pex{true};
    bool lsd{true};
    bool sequential{false};
    bool preallocate{false};
    int peersPerTorrent{100};
    int uploadsPerTorrent{4};
    QStringList trackers;    ///< Added to the new public torrents.
    QString ipFilter;        ///< File of the refused addresses, DAT or P2P.
    QList<QPair<QString, QString>> native; ///< Options with the names of libtorrent.
    bool openPort{true};     ///< Asks the router to open the port (UPnP, NAT-PMP).
    bool encrypt{false};     ///< Refuses the unencrypted connections.
    bool startPaused{false};
};

/// Range of refused addresses.
struct AddressRange
{
    QString first;
    QString last;
};
/// Reads the lists of eMule ("1.2.3.0 - 1.2.3.255 , 100 , name") and of PeerGuardian
/// ("name:1.2.3.0-1.2.3.255"). A DAT entry above the level 127 is accepted by the filter.
[[nodiscard]] QList<AddressRange> readAddressFilter(const QByteArray& text);

/// Downloads magnet links and torrent files. The session, which contacts the network, only
/// starts with the first torrent. Each torrent is saved in its own file, so an interrupted
/// download continues where it stopped.
class TorrentEngine final : public DownloadEngine
{
public:
    using OptionsProvider = std::function<TorrentOptions()>;

    /// `directory` contains the state of the engine.
    TorrentEngine(HttpClient& http, OptionsProvider options, QString directory);
    ~TorrentEngine() override;

    [[nodiscard]] Status resumeSession() override;
    /// Accepts "magnet:" and the address of a torrent file. Slow for the second one.
    [[nodiscard]] Status add(const QUrl& link, const QString& name) override;
    /// Adds the content of a torrent file.
    [[nodiscard]] Status addFile(const QByteArray& content);
    [[nodiscard]] QList<Transfer> transfers() override;
    [[nodiscard]] Status pause(const QString& id) override;
    [[nodiscard]] Status resume(const QString& id) override;
    [[nodiscard]] Status remove(const QString& id) override;
    void close() override;

    /// Applies the options to a running session.
    /// Changes the speeds without the other options. Bytes per second; 0 for no limit.
    void setSpeeds(qint64 download, qint64 upload);
    /// Totals of the session. The packets are only known for the search of peers.
    struct Traffic
    {
        quint64 received{0}, sent{0}, searchReceived{0}, searchSent{0}, searchPacketsIn{0}, searchPacketsOut{0};
    };
    [[nodiscard]] Traffic traffic() const;
    void applyOptions();
    /// Port that receives the connections; 0 when the session does not run.
    [[nodiscard]] int port() const;

    /// Recognizes the links of this engine: "magnet:", "*.torrent" or "...#torrent".
    [[nodiscard]] static bool accepts(const QUrl& link);

private:
    class Session;

    [[nodiscard]] Status start();

    HttpClient& m_http;
    OptionsProvider m_options;
    QString m_directory;
    mutable QMutex m_mutex; ///< Protects the life of the session, not its state.
    bool m_closed{false};
    std::unique_ptr<Session> m_session;
};

} // namespace mse
