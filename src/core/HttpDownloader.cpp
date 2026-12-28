#include "core/HttpDownloader.h"

#include "core/Files.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>

namespace mse {
namespace {

constexpr int kMaxAttempts = 3;

const QString kPrefix = QStringLiteral("http:");

qint64 totalSize(const HttpResponse& head)
{
    // "bytes 100-199/200" for a part, else the length of the body.
    const QByteArray range = head.headers.value("content-range");
    const QByteArray value = head.status == 206 ? range.mid(range.lastIndexOf('/') + 1) : head.headers.value("content-length");
    bool number = false;
    const qint64 size = value.trimmed().toLongLong(&number);
    return number && size >= 0 ? size : -1;
}

/// Speed over the last seconds.
class Speedometer
{
public:
    qint64 add(qint64 bytes)
    {
        m_bytes += bytes;
        const auto now = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(now - m_start).count();
        if (seconds >= 1) {
            m_speed = qint64(double(m_bytes) / seconds);
            m_bytes = 0;
            m_start = now;
        }
        return m_speed;
    }

private:
    std::chrono::steady_clock::time_point m_start{std::chrono::steady_clock::now()};
    qint64 m_bytes{0};
    qint64 m_speed{0};
};

} // namespace

QString safeFileName(const QString& name)
{
    static const QRegularExpression forbidden(QStringLiteral("[/\\\\\\x{00}-\\x{1f}\\x{7f}-\\x{9f}\\x{200e}\\x{200f}\\x{202a}-\\x{202e}\\x{2066}-\\x{2069}]+"),
                                              QRegularExpression::UseUnicodePropertiesOption);
    QString safe = name;
    safe.replace(forbidden, QStringLiteral("_"));
    while (safe.startsWith(u'.') || safe.startsWith(u' ')) { // A hidden file would surprise the user.
        safe.remove(0, 1);
    }
    safe = safe.trimmed();
    if (safe.toUtf8().size() > 200) { // The file systems allow 255 bytes, and a suffix may be added.
        const QString extension = safe.section(u'.', -1).left(12);
        while (safe.toUtf8().size() > 180) {
            safe.chop(1);
        }
        safe += u'.' + extension;
    }
    return safe.isEmpty() ? QStringLiteral("download") : safe;
}

QString freePath(const QString& folder, const QString& name)
{
    const QDir directory(folder);
    const QString safe = safeFileName(name);
    static const QRegularExpression parts(QStringLiteral("^(.+?)((?:\\.tar)?\\.[^.]{1,12})?$"));
    const auto match = parts.match(safe);
    QString path = directory.filePath(safe);
    for (int i = 1; QFileInfo::exists(path) || QFileInfo(path).isSymLink(); ++i) {
        path = directory.filePath(QStringLiteral("%1 (%2)%3").arg(match.captured(1)).arg(i).arg(match.captured(2)));
    }
    return path;
}

QString fileNameOf(const HttpResponse& response)
{
    const QString header = QString::fromUtf8(response.headers.value("content-disposition"));
    static const QRegularExpression extended(QStringLiteral("filename\\*\\s*=\\s*(?:utf-8|iso-8859-1)''([^;]+)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression simple(QStringLiteral("filename\\s*=\\s*(?:\"([^\"]*)\"|([^;]+))"), QRegularExpression::CaseInsensitiveOption);
    if (const auto match = extended.match(header); match.hasMatch()) {
        return QUrl::fromPercentEncoding(match.captured(1).trimmed().toLatin1());
    }
    if (const auto match = simple.match(header); match.hasMatch()) {
        return match.captured(1).isEmpty() ? match.captured(2).trimmed() : match.captured(1);
    }
    return response.url.fileName(QUrl::FullyDecoded);
}

HttpDownloader::HttpDownloader(HttpClient& http, OptionsProvider options, QString state)
    : m_http(http), m_options(std::move(options)), m_state(std::move(state))
{
}

HttpDownloader::~HttpDownloader()
{
    close();
}

Status HttpDownloader::resumeSession()
{
    const std::unique_lock lock(m_mutex);
    if (m_loaded) {
        return {};
    }
    m_loaded = true;
    const auto content = readFile(m_state);
    for (const auto& value : QJsonDocument::fromJson(content.value_or(QByteArray())).array()) {
        const auto object = value.toObject();
        auto item = std::make_shared<Item>();
        Transfer& transfer = item->transfer;
        item->url = QUrl(object[QStringLiteral("url")].toString());
        item->tag = object[QStringLiteral("tag")].toString().toLatin1();
        item->part = object[QStringLiteral("part")].toString();
        transfer.id = object[QStringLiteral("id")].toString();
        transfer.name = object[QStringLiteral("name")].toString();
        transfer.size = object[QStringLiteral("size")].toInteger(-1);
        transfer.path = object[QStringLiteral("path")].toString();
        transfer.error = object[QStringLiteral("error")].toString();
        transfer.done = QFileInfo(item->part).size();
        const QString state = object[QStringLiteral("state")].toString();
        transfer.state = state == QLatin1String("finished") ? TransferState::Finished
                         : state == QLatin1String("failed") ? TransferState::Failed
                         : state == QLatin1String("paused") ? TransferState::Paused : TransferState::Waiting;
        if (transfer.id.startsWith(kPrefix) && (item->url.isValid() || transfer.isComplete())) {
            m_items.append(std::move(item));
        }
    }
    startWorkers();
    return {};
}

void HttpDownloader::save() const
{
    QJsonArray entries;
    for (const auto& item : m_items) {
        const Transfer& transfer = item->transfer;
        const char* state = transfer.isComplete() ? "finished" : transfer.state == TransferState::Failed ? "failed"
                            : transfer.state == TransferState::Paused ? "paused" : "waiting";
        entries.append(QJsonObject{{QStringLiteral("id"), transfer.id}, {QStringLiteral("name"), transfer.name},
                                   {QStringLiteral("url"), item->url.toString(QUrl::FullyEncoded)},
                                   {QStringLiteral("tag"), QString::fromLatin1(item->tag)}, {QStringLiteral("part"), item->part},
                                   {QStringLiteral("size"), transfer.size}, {QStringLiteral("path"), transfer.path},
                                   {QStringLiteral("error"), transfer.error}, {QStringLiteral("state"), QLatin1String(state)}});
    }
    if (const auto written = writeFile(m_state, QJsonDocument(entries).toJson()); !written) {
        qWarning("Downloads: %s", qPrintable(written.error().message));
    }
}

void HttpDownloader::startWorkers()
{
    const bool waiting = std::ranges::any_of(m_items, [](const auto& item) { return item->transfer.state == TransferState::Waiting; });
    const auto wanted = size_t(std::clamp(m_options().parallel, 1, 8));
    while (waiting && !m_closing && m_workers.size() < wanted) {
        m_workers.emplace_back([this] { work(); });
    }
    m_wake.notify_all();
}

HttpDownloader::ItemPointer HttpDownloader::find(const QString& id) const
{
    const auto it = std::ranges::find_if(m_items, [&id](const auto& item) { return item->transfer.id == id; });
    return it == m_items.end() ? nullptr : *it;
}

Status HttpDownloader::add(const QUrl& link, const QString& name)
{
    if (const auto ready = resumeSession(); !ready) {
        return ready;
    }
    if (!link.isValid() || link.host().isEmpty() || !link.scheme().startsWith(QLatin1String("http"))) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("Unsupported address"));
    }
    const std::unique_lock lock(m_mutex);
    if (m_closing) {
        return fail(ErrorCode::Cancelled, QStringLiteral("The program is closing"));
    }
    for (const auto& item : m_items) {
        if (item->url == link && !item->transfer.isComplete()) {
            return fail(ErrorCode::InvalidArgument, QStringLiteral("This file is already in the list"));
        }
    }
    auto item = std::make_shared<Item>();
    const QString id = QUuid::createUuid().toString(QUuid::Id128);
    item->url = link;
    item->transfer.id = kPrefix + id;
    const QString file = link.fileName(QUrl::FullyDecoded);
    item->transfer.name = safeFileName(file.isEmpty() ? name : file);
    item->part = QDir(m_options().incomplete).filePath(id + QStringLiteral(".part"));
    m_items.append(std::move(item));
    save();
    startWorkers();
    return {};
}

QList<Transfer> HttpDownloader::transfers()
{
    const std::unique_lock lock(m_mutex);
    QList<Transfer> list;
    for (const auto& item : m_items) {
        list.append(item->transfer);
    }
    return list;
}

Status HttpDownloader::pause(const QString& id)
{
    const std::unique_lock lock(m_mutex);
    const auto item = find(id);
    if (!item) {
        return fail(ErrorCode::NotFound, QStringLiteral("This download does not exist"));
    }
    if (!item->transfer.isComplete()) {
        item->transfer.state = TransferState::Paused;
        item->transfer.downloadSpeed = 0;
        item->stop.request_stop();
        save();
    }
    return {};
}

Status HttpDownloader::resume(const QString& id)
{
    const std::unique_lock lock(m_mutex);
    const auto item = find(id);
    if (!item) {
        return fail(ErrorCode::NotFound, QStringLiteral("This download does not exist"));
    }
    if (item->transfer.state == TransferState::Paused || item->transfer.state == TransferState::Failed) {
        item->transfer.state = TransferState::Waiting;
        item->transfer.error.clear();
        save();
        startWorkers();
    }
    return {};
}

Status HttpDownloader::remove(const QString& id)
{
    const std::unique_lock lock(m_mutex);
    const auto item = find(id);
    if (!item) {
        return fail(ErrorCode::NotFound, QStringLiteral("This download does not exist"));
    }
    item->removed = true;
    item->stop.request_stop();
    if (!item->active) { // Else the worker deletes it.
        QFile::remove(item->part);
    }
    m_items.removeOne(item);
    save();
    return {};
}

void HttpDownloader::close()
{
    std::vector<std::jthread> workers;
    {
        const std::unique_lock lock(m_mutex);
        m_closing = true;
        for (const auto& item : m_items) {
            item->stop.request_stop();
        }
        workers.swap(m_workers);
    }
    m_wake.notify_all();
}

void HttpDownloader::work()
{
    std::unique_lock lock(m_mutex);
    while (!m_closing) {
        const auto it = std::ranges::find_if(m_items, [](const auto& item) {
            return item->transfer.state == TransferState::Waiting && !item->active;
        });
        if (it == m_items.end()) {
            m_wake.wait(lock);
            continue;
        }
        const ItemPointer item = *it;
        item->active = true;
        item->stop = std::stop_source();
        lock.unlock();
        download(item);
        lock.lock();
        item->active = false;
        if (item->removed) {
            QFile::remove(item->part);
        } else {
            save();
        }
    }
}

void HttpDownloader::download(const ItemPointer& item)
{
    const HttpDownloadOptions options = m_options();
    const auto stop = item->stop.get_token();
    const auto finish = [this, &item](const Status& status) {
        const std::unique_lock lock(m_mutex);
        Transfer& transfer = item->transfer;
        transfer.downloadSpeed = 0;
        if (status) {
            transfer.state = TransferState::Finished;
        } else if (transfer.state == TransferState::Paused || transfer.state == TransferState::Waiting) {
            return; // Paused, perhaps resumed since: the partial file is kept.
        } else if (item->stop.stop_requested()) {
            transfer.state = TransferState::Waiting; // The program closes: continue next time.
        } else {
            transfer.state = TransferState::Failed;
            transfer.error = status.error().message;
        }
    };
    {
        const std::unique_lock lock(m_mutex);
        if (item->transfer.state != TransferState::Waiting) {
            return;
        }
        item->transfer.state = TransferState::Downloading;
    }
    if (!QDir().mkpath(QFileInfo(item->part).path())) {
        return finish(fail(ErrorCode::Io, QStringLiteral("The folder %1 cannot be created").arg(QFileInfo(item->part).path())));
    }
    QFile file(item->part);
    Status status;
    for (int attempt = 1; attempt <= kMaxAttempts; ++attempt) {
        if (!file.open(QIODevice::ReadWrite)) {
            return finish(fail(ErrorCode::Io, QStringLiteral("%1: %2").arg(item->part, file.errorString())));
        }
        const qint64 known = file.size();
        HttpRequest request;
        request.url = item->url;
        request.viaTor = item->url.host().endsWith(QLatin1String(".onion"));
        request.timeout = std::chrono::seconds(60);
        request.maxSpeed = options.maxSpeed;
        if (known > 0 && !item->tag.isEmpty()) {
            request.headers["Range"] = "bytes=" + QByteArray::number(known) + '-';
            request.headers["If-Range"] = item->tag; // Another version of the file is sent whole.
        }
        Status refused;
        bool started = false;
        Speedometer speed;
        const auto stopping = item->stop.get_token();
        request.receiver = [&](const HttpResponse& head, const char* data, qsizetype size) {
            m_gate.pass(size, stopping);
            if (!started) {
                started = true;
                const bool page = head.headers.value("content-type").toLower().startsWith("text/html");
                const QString name = fileNameOf(head);
                if (page && !name.contains(QRegularExpression(QStringLiteral("\\.x?html?$"), QRegularExpression::CaseInsensitiveOption))) {
                    refused = fail(ErrorCode::Format, QStringLiteral("%1 sent a web page instead of a file. Open the link in the browser.").arg(head.url.host()));
                    return false;
                }
                const qint64 offset = head.status == 206 ? known : 0;
                if (!file.resize(offset) || !file.seek(offset)) {
                    refused = fail(ErrorCode::Io, file.errorString());
                    return false;
                }
                const QByteArray tag = head.headers.value("etag");
                const std::unique_lock lock(m_mutex);
                // A weak tag does not guarantee the same bytes.
                item->tag = tag.isEmpty() || tag.startsWith("W/") ? head.headers.value("last-modified") : tag;
                item->transfer.size = totalSize(head);
                item->transfer.done = offset;
                item->transfer.name = safeFileName(name.isEmpty() ? item->transfer.name : name);
                save();
            }
            if (file.write(data, size) != size) {
                refused = fail(ErrorCode::Io, file.errorString());
                return false;
            }
            const std::unique_lock lock(m_mutex);
            item->transfer.done += size;
            item->transfer.downloadSpeed = speed.add(size);
            return true;
        };
        const auto response = m_http.send(request, stop);
        const bool flushed = file.flush();
        file.close();
        status = !refused ? refused : checkStatus(response, request);
        if (status && !flushed) {
            status = fail(ErrorCode::Io, file.errorString());
        }
        if (status) {
            const std::unique_lock lock(m_mutex);
            if (item->transfer.size >= 0 && item->transfer.done != item->transfer.size) {
                status = fail(ErrorCode::Network, QStringLiteral("The connection ended before the end of the file"));
            }
        }
        if (response && response->status == 416) { // The partial file is longer than the real one.
            QFile::remove(item->part);
            continue;
        }
        const bool transient = !status && refused && (status.error().code == ErrorCode::Network || status.error().code == ErrorCode::Timeout) &&
                               (!response || response->status < 400);
        if (!transient || stop.stop_requested()) {
            break;
        }
    }
    if (status) {
        status = stop.stop_requested() ? fail(ErrorCode::Cancelled, {}) : complete(*item, options);
    }
    finish(status);
}

Status HttpDownloader::complete(Item& item, const HttpDownloadOptions& options)
{
    QString name;
    {
        const std::unique_lock lock(m_mutex);
        item.transfer.state = TransferState::Completing;
        name = item.transfer.name;
    }
    if (!QDir().mkpath(options.folder)) {
        return fail(ErrorCode::Io, QStringLiteral("The folder %1 cannot be created").arg(options.folder));
    }
    const QString path = freePath(options.folder, name);
    if (!QFile::rename(item.part, path)) { // Copies to another file system, never replaces a file.
        return fail(ErrorCode::Io, QStringLiteral("The file cannot be moved to %1").arg(path));
    }
    const std::unique_lock lock(m_mutex);
    item.transfer.path = path;
    item.transfer.name = QFileInfo(path).fileName();
    item.transfer.size = item.transfer.done;
    return {};
}

} // namespace mse
