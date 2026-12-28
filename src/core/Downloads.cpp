#include "core/Downloads.h"

#include <QDir>

namespace mse {

Downloads::Downloads(std::unique_ptr<HttpDownloader> files, std::unique_ptr<TorrentEngine> torrents, std::unique_ptr<Ed2kEngine> ed2k,
                     std::unique_ptr<MediaEngine> media, const QString& directory)
    : m_files(std::move(files)), m_torrents(std::move(torrents)), m_ed2k(std::move(ed2k)), m_media(std::move(media)), m_lock(directory + QStringLiteral("/downloads.lock"))
{
    QDir().mkpath(directory);
    m_lock.setStaleLockTime(0); // A long download is not a dead process.
}

Downloads::~Downloads()
{
    close();
}

QUrl Downloads::linkOf(const SearchResult& result)
{
    if (result.opensSearch) {
        return {};
    }
    const auto isFile = [](const QUrl& url) {
        const QString extension = url.fileName().section(u'.', -1).toLower();
        return url.fileName().contains(u'.') && extension != QLatin1String("html") && categoryOfExtension(extension);
    };
    if (result.url.scheme() == QLatin1String("ed2k") || TorrentEngine::accepts(result.url)) {
        return result.url;
    }
    if (TorrentEngine::accepts(result.file)) { // It contains the trackers, which a hash does not.
        return result.file;
    }
    if (const QUrl magnet = magnetLink(result.hash, result.title); !magnet.isEmpty()) {
        return magnet;
    }
    return !result.file.isEmpty() ? result.file : isFile(result.url) || isMediaPage(result.url) ? result.url : QUrl();
}

std::optional<TorrentLink> Downloads::torrentOf(const SearchResult& result)
{
    const QUrl link = linkOf(result);
    if (!TorrentEngine::accepts(link)) {
        return std::nullopt;
    }
    return TorrentLink{link, link.scheme() == QLatin1String("magnet") ? link : magnetLink(result.hash, result.title), result.title, result.sourceName, result.size, {}, false};
}

bool Downloads::isPeerToPeer(const QUrl& link)
{
    return link.scheme() == QLatin1String("ed2k") || TorrentEngine::accepts(link);
}

Status Downloads::acquire()
{
    const QMutexLocker lock(&m_mutex);
    if (m_lock.isLocked() || m_lock.tryLock()) {
        return {};
    }
    return fail(ErrorCode::Unavailable, QStringLiteral("Another window or command of this program manages the downloads"));
}

Status Downloads::resumeSession()
{
    if (const auto acquired = acquire(); !acquired) {
        return acquired;
    }
    Status first;
    for (DownloadEngine* engine : std::initializer_list<DownloadEngine*>{m_files.get(), m_torrents.get(), m_ed2k.get(), m_media.get()}) {
        if (const auto resumed = engine->resumeSession(); !resumed && first) {
            first = resumed;
        }
    }
    return first;
}

Status Downloads::add(const QUrl& link, const QString& name)
{
    if (const auto acquired = acquire(); !acquired) {
        return acquired;
    }
    if (link.scheme() == QLatin1String("ed2k")) {
        return m_ed2k->add(link, name);
    }
    if (isMediaPage(link)) {
        return m_media->add(link, name);
    }
    return TorrentEngine::accepts(link) ? m_torrents->add(link, name) : m_files->add(link, name);
}

QList<Transfer> Downloads::transfers()
{
    return m_files->transfers() + m_torrents->transfers() + m_ed2k->transfers() + m_media->transfers();
}

DownloadEngine* Downloads::engineOf(const QString& id) const
{
    const QString protocol = id.section(u':', 0, 0);
    if (protocol == protocolId(Protocol::Torrent)) {
        return m_torrents.get();
    }
    if (protocol == protocolId(Protocol::Media)) {
        return m_media.get();
    }
    return protocol == protocolId(Protocol::Ed2k) ? static_cast<DownloadEngine*>(m_ed2k.get()) : m_files.get();
}

Status Downloads::pause(const QString& id)
{
    return engineOf(id)->pause(id);
}

Status Downloads::resume(const QString& id)
{
    return engineOf(id)->resume(id);
}

Status Downloads::remove(const QString& id)
{
    return engineOf(id)->remove(id);
}

Status Downloads::connectEd2k(std::stop_token stop)
{
    const auto acquired = acquire();
    return acquired ? m_ed2k->connect(std::move(stop)) : acquired;
}

void Downloads::applyOptions()
{
    m_torrents->applyOptions();
    m_ed2k->applyOptions();
}

void Downloads::setSmoothing(const SmoothingOptions& download, const SmoothingOptions& upload)
{
    m_smoothing = {}; // Stops the previous thread.
    m_smoothDownload = download;
    m_smoothUpload = upload;
    if (download.enabled || upload.enabled) {
        m_smoothing = std::jthread([this](const std::stop_token& stop) { smooth(stop); });
    }
}

void Downloads::smooth(const std::stop_token& stop)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(mutex);
    Smoother incoming, outgoing;
    while (!stop.stop_requested()) {
        Smoother::Speeds down{}, up{};
        for (const auto& transfer : transfers()) {
            if (transfer.protocol == Protocol::Media) { // A separate program, without a common limit.
                continue;
            }
            down[size_t(transfer.protocol)] += transfer.downloadSpeed;
            up[size_t(transfer.protocol)] += transfer.uploadSpeed;
        }
        up[size_t(Protocol::Ed2k)] = m_ed2k->status().uploadSpeed; // The shared files are not in the list.
        const auto in = incoming.limits(down, m_smoothDownload);
        const auto out = outgoing.limits(up, m_smoothUpload);
        m_files->setSpeed(in[size_t(Protocol::Http)]);
        m_torrents->setSpeeds(in[size_t(Protocol::Torrent)], out[size_t(Protocol::Torrent)]);
        m_ed2k->setSpeeds(in[size_t(Protocol::Ed2k)], out[size_t(Protocol::Ed2k)]);
        wake.wait_for(lock, stop, std::chrono::seconds(1), [] { return false; });
    }
    m_files->setSpeed(0);
    m_torrents->setSpeeds(0, 0);
    m_ed2k->setSpeeds(0, 0);
}

void Downloads::close()
{
    m_smoothing = {};
    m_files->close();
    m_torrents->close();
    m_ed2k->close();
    m_media->close();
}

} // namespace mse
