#include "core/MediaEngine.h"

#include "core/AddressPolicy.h"
#include "core/Files.h"
#include "core/HttpDownloader.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

#include <csignal>
#include <unistd.h>

namespace mse {
namespace {

const QString kPrefix = QStringLiteral("media:");

/// Files that the program writes for itself.
bool isInternal(const QString& name)
{
    return name.startsWith(u'.') || name.endsWith(QLatin1String(".log")) || name.endsWith(QLatin1String(".part")) || name.endsWith(QLatin1String(".ytdl"));
}

qint64 folderSize(const QString& directory)
{
    qint64 size = 0;
    for (QDirIterator files(directory, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); files.hasNext();) {
        files.next();
        size += files.fileInfo().size();
    }
    return size;
}

} // namespace

bool isMediaPage(const QUrl& url)
{
    struct Site
    {
        const char* host;
        const char* path;
    };
    static const QList<QPair<QRegularExpression, QRegularExpression>> sites = [] {
        QList<QPair<QRegularExpression, QRegularExpression>> list;
        for (const auto& [host, path] : std::initializer_list<Site>{
                 {"(www\\.|m\\.|music\\.)?youtube\\.com", "/(watch|shorts/.+|live/.+)"}, {"youtu\\.be", "/.+"}, {"(www\\.)?dailymotion\\.com", "/video/.+"}, {"dai\\.ly", "/.+"},
                 {"(www\\.)?arte\\.tv", "/[a-z]{2}/videos/.+"}, {"odysee\\.com", "/.+:.+"}, {"(www\\.)?mixcloud\\.com", "/[^/]+/[^/]+/?"}, {"hearthis\\.at", "/[^/]+/[^/]+/?"},
                 {"audius\\.co", "/[^/]+/.+"}, {"(www\\.)?nts\\.live", "/shows/.+/episodes/.+"}, {"(www\\.)?soundcloud\\.com", "/[^/]+/.+"}, {"(www\\.)?vimeo\\.com", "/\\d+.*"},
                 {".+", "/(w|videos/watch)/[A-Za-z0-9-]{20,40}"}}) { // PeerTube has many servers.
            list.append({QRegularExpression(QRegularExpression::anchoredPattern(QLatin1String(host))), QRegularExpression(QRegularExpression::anchoredPattern(QLatin1String(path)))});
        }
        return list;
    }();
    return url.scheme() == QLatin1String("https") && !isHiddenHost(url.host()) &&
           std::ranges::any_of(sites, [&url](const auto& site) { return site.first.match(url.host()).hasMatch() && site.second.match(url.path()).hasMatch(); });
}

bool isAudioPage(const QUrl& url)
{
    static const QRegularExpression hosts(QStringLiteral("^(music\\.youtube\\.com|(www\\.)?(mixcloud\\.com|hearthis\\.at|audius\\.co|nts\\.live|soundcloud\\.com))$"));
    return isMediaPage(url) && hosts.match(url.host()).hasMatch();
}

QString findMediaProgram(const QString& chosen)
{
    if (!chosen.isEmpty()) {
        return QFileInfo(chosen).isExecutable() && QFileInfo(chosen).isFile() ? chosen : QString();
    }
    const QString name = QStringLiteral("generic-video-downloader");
    const QString found = QStandardPaths::findExecutable(name);
    // A program that a desktop starts does not always have the personal folder in its path.
    return found.isEmpty() ? QStandardPaths::findExecutable(name, {QDir::homePath() + QStringLiteral("/.local/bin")}) : found;
}

QStringList mediaArguments(const QUrl& page, const MediaOptions& options, const QString& directory)
{
    const bool audio = options.content == QLatin1String("audio") || (options.content != QLatin1String("video") && isAudioPage(page));
    QStringList arguments{QStringLiteral("--ui"), QStringLiteral("plain"), QStringLiteral("--no-color"), QStringLiteral("--no-wizard"),
                          QStringLiteral("-m"), audio ? QStringLiteral("audio") : QStringLiteral("video")};
    arguments += audio ? QStringList{QStringLiteral("-a"), options.audioFormat}
                       : QStringList{QStringLiteral("-v"), options.videoFormat, QStringLiteral("-q"), options.quality};
    return arguments + QStringList{QStringLiteral("-o"), directory, page.toString(QUrl::FullyEncoded)};
}

MediaEngine::MediaEngine(OptionsProvider options, QString state) : m_options(std::move(options)), m_state(std::move(state)) {}

MediaEngine::~MediaEngine()
{
    close();
}

Status MediaEngine::resumeSession()
{
    const std::unique_lock lock(m_mutex);
    if (std::exchange(m_loaded, true)) {
        return {};
    }
    for (const auto& value : QJsonDocument::fromJson(readFile(m_state).value_or(QByteArray())).array()) {
        const auto object = value.toObject();
        const QUrl url(object[QStringLiteral("url")].toString());
        if (!isMediaPage(url)) {
            continue;
        }
        auto item = std::make_shared<Item>();
        item->url = url;
        item->directory = object[QStringLiteral("directory")].toString();
        item->transfer.id = object[QStringLiteral("id")].toString();
        item->transfer.protocol = Protocol::Media;
        item->transfer.name = object[QStringLiteral("name")].toString();
        item->transfer.path = object[QStringLiteral("path")].toString();
        item->transfer.error = object[QStringLiteral("error")].toString();
        item->transfer.state = !item->transfer.path.isEmpty() ? TransferState::Finished
                               : object[QStringLiteral("paused")].toBool() ? TransferState::Paused
                               : item->transfer.error.isEmpty() ? TransferState::Waiting : TransferState::Failed;
        m_items.append(std::move(item));
    }
    m_worker = std::jthread([this](const std::stop_token& stop) { work(stop); });
    return {};
}

Status MediaEngine::add(const QUrl& link, const QString& name)
{
    if (!isMediaPage(link)) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("This page is not a known audio or video page"));
    }
    const MediaOptions options = m_options();
    if (!options.allowed) {
        return fail(ErrorCode::Blocked, QStringLiteral("The program generic-video-downloader does not go through Tor"));
    }
    if (findMediaProgram(options.program).isEmpty()) {
        return fail(ErrorCode::Unavailable, QStringLiteral("Install the program generic-video-downloader, or choose its path in the settings of the downloads"));
    }
    if (const auto resumed = resumeSession(); !resumed) {
        return resumed;
    }
    const std::unique_lock lock(m_mutex);
    const QString key = QString::fromLatin1(QCryptographicHash::hash(link.toEncoded(), QCryptographicHash::Sha256).toHex().left(16));
    if (const auto known = find(kPrefix + key)) {
        if (known->transfer.state == TransferState::Failed || known->transfer.state == TransferState::Paused) {
            known->transfer.state = TransferState::Waiting;
            m_wake.notify_all();
        }
        return {};
    }
    auto item = std::make_shared<Item>();
    item->url = link;
    item->directory = options.incomplete + QStringLiteral("/media-") + key;
    item->transfer.id = kPrefix + key;
    item->transfer.protocol = Protocol::Media;
    item->transfer.name = name.isEmpty() ? link.toString() : name;
    m_items.append(std::move(item));
    save();
    m_wake.notify_all();
    return {};
}

MediaEngine::ItemPointer MediaEngine::find(const QString& id) const
{
    const auto it = std::ranges::find_if(m_items, [&id](const ItemPointer& item) { return item->transfer.id == id; });
    return it == m_items.cend() ? nullptr : *it;
}

QList<Transfer> MediaEngine::transfers()
{
    const std::unique_lock lock(m_mutex);
    QList<Transfer> list;
    for (const auto& item : std::as_const(m_items)) {
        list.append(item->transfer);
    }
    return list;
}

Status MediaEngine::pause(const QString& id)
{
    const std::unique_lock lock(m_mutex);
    const auto item = find(id);
    if (!item) {
        return fail(ErrorCode::NotFound, QStringLiteral("unknown download"));
    }
    if (!item->transfer.isComplete()) {
        item->transfer.state = TransferState::Paused;
        item->transfer.downloadSpeed = 0;
        item->stop.request_stop();
        save();
    }
    return {};
}

Status MediaEngine::resume(const QString& id)
{
    const std::unique_lock lock(m_mutex);
    const auto item = find(id);
    if (!item) {
        return fail(ErrorCode::NotFound, QStringLiteral("unknown download"));
    }
    if (item->transfer.state == TransferState::Paused || item->transfer.state == TransferState::Failed) {
        item->transfer.state = TransferState::Waiting;
        item->transfer.error.clear();
        save();
        m_wake.notify_all();
    }
    return {};
}

Status MediaEngine::remove(const QString& id)
{
    const std::unique_lock lock(m_mutex);
    const auto item = find(id);
    if (!item) {
        return fail(ErrorCode::NotFound, QStringLiteral("unknown download"));
    }
    item->removed = true;
    item->stop.request_stop();
    if (!item->active) {
        QDir(item->directory).removeRecursively();
    }
    m_items.removeOne(item);
    save();
    return {};
}

void MediaEngine::close()
{
    if (m_worker.joinable()) {
        m_worker.request_stop();
        m_worker.join();
        const std::unique_lock lock(m_mutex);
        save();
    }
}

void MediaEngine::work(const std::stop_token& closing)
{
    std::unique_lock lock(m_mutex);
    const auto next = [this] {
        const auto it = std::ranges::find_if(m_items, [](const ItemPointer& item) { return item->transfer.state == TransferState::Waiting && !item->active; });
        return it == m_items.cend() ? ItemPointer() : *it;
    };
    while (m_wake.wait(lock, closing, [&next] { return next() != nullptr; })) {
        const auto item = next();
        item->active = true;
        item->stop = {};
        item->transfer.state = TransferState::Metadata;
        const std::stop_callback interrupted(closing, [stop = item->stop]() mutable { stop.request_stop(); });
        lock.unlock();
        const auto outcome = download(item, item->stop.get_token());
        lock.lock();
        item->active = false;
        item->transfer.downloadSpeed = 0;
        if (item->removed) {
            QDir(item->directory).removeRecursively();
        } else if (outcome) {
            item->transfer.state = TransferState::Finished;
        } else if (item->stop.stop_requested()) {
            // A pause already changed the state. A closed program continues at the next start.
            item->transfer.state = item->transfer.state == TransferState::Paused ? TransferState::Paused : TransferState::Waiting;
            if (closing.stop_requested()) {
                break;
            }
        } else {
            item->transfer.state = TransferState::Failed;
            item->transfer.error = outcome.error().message;
        }
        save();
    }
}

Status MediaEngine::download(const ItemPointer& item, const std::stop_token& stop)
{
    const MediaOptions options = m_options();
    const QString program = findMediaProgram(options.program);
    if (program.isEmpty() || !options.allowed) {
        return fail(ErrorCode::Unavailable, QStringLiteral("The program generic-video-downloader cannot be used"));
    }
    if (!QDir().mkpath(item->directory)) {
        return fail(ErrorCode::Io, QStringLiteral("The folder %1 cannot be created").arg(item->directory));
    }
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.setStandardInputFile(QProcess::nullDevice()); // It then never asks to install anything.
    process.setWorkingDirectory(item->directory);
    process.setChildProcessModifier([] { ::setpgid(0, 0); }); // Its own children stop with it.
    process.start(program, mediaArguments(item->url, options, item->directory));
    if (!process.waitForStarted(10000)) {
        return fail(ErrorCode::Unavailable, QStringLiteral("%1 cannot start: %2").arg(program, process.errorString()));
    }
    const auto group = pid_t(process.processId());
    qint64 before = 0;
    QString lastLine;
    while (process.state() != QProcess::NotRunning) {
        if (stop.stop_requested()) {
            ::kill(-group, SIGTERM);
            if (!process.waitForFinished(3000)) {
                ::kill(-group, SIGKILL);
                process.waitForFinished(2000);
            }
            return fail(ErrorCode::Cancelled, QStringLiteral("Cancelled"));
        }
        process.waitForFinished(500);
        const QString output = QString::fromUtf8(process.readAll());
        static const QRegularExpression separators(QStringLiteral("[\\r\\n]+"));
        for (const auto& line : output.split(separators, Qt::SkipEmptyParts)) {
            lastLine = line.contains(u'✖') || lastLine.isEmpty() ? line.simplified() : lastLine;
        }
        const qint64 size = folderSize(item->directory);
        const std::unique_lock lock(m_mutex);
        if (item->transfer.state != TransferState::Paused) {
            item->transfer.state = output.contains(u'♪') && output.contains(QLatin1String("Conversion")) ? TransferState::Completing
                                   : size > before ? TransferState::Downloading : item->transfer.state;
        }
        item->transfer.done = size;
        item->transfer.downloadSpeed = std::max<qint64>(0, (size - before) * 2);
        before = size;
    }
    const auto path = collect(*item, options);
    if (!path) {
        return fail(path.error().code, lastLine.isEmpty() ? path.error().message : lastLine.left(300));
    }
    QDir(item->directory).removeRecursively();
    const std::unique_lock lock(m_mutex);
    item->transfer.path = *path;
    item->transfer.name = QFileInfo(*path).fileName();
    item->transfer.size = item->transfer.done = QFileInfo(*path).size();
    return {};
}

Result<QString> MediaEngine::collect(const Item& item, const MediaOptions& options) const
{
    QString first;
    for (const auto& file : QDir(item.directory).entryInfoList(QDir::Files | QDir::NoSymLinks, QDir::Size)) {
        if (isInternal(file.fileName())) {
            continue;
        }
        QDir().mkpath(options.folder);
        const QString target = freePath(options.folder, file.fileName());
        if (!QFile::rename(file.filePath(), target)) {
            return fail(ErrorCode::Io, QStringLiteral("%1 cannot be moved to the folder of the downloads").arg(file.fileName()));
        }
        first = first.isEmpty() ? target : first;
    }
    return first.isEmpty() ? Result<QString>(fail(ErrorCode::NotFound, QStringLiteral("The program found nothing to download on this page"))) : Result<QString>(first);
}

void MediaEngine::save() const
{
    QJsonArray list;
    for (const auto& item : m_items) {
        const auto& transfer = item->transfer;
        list.append(QJsonObject{{QStringLiteral("id"), transfer.id}, {QStringLiteral("url"), item->url.toString(QUrl::FullyEncoded)}, {QStringLiteral("name"), transfer.name},
                                {QStringLiteral("directory"), item->directory}, {QStringLiteral("path"), transfer.path}, {QStringLiteral("error"), transfer.error},
                                {QStringLiteral("paused"), transfer.state == TransferState::Paused}});
    }
    if (const auto saved = writeFile(m_state, QJsonDocument(list).toJson(QJsonDocument::Compact)); !saved) {
        qWarning("%s", qPrintable(saved.error().message));
    }
}

} // namespace mse
