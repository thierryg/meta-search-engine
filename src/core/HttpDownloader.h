/// @file HttpDownloader.h
/// Downloads of files with HTTP: books, archives, applications...
#pragma once

#include "core/Bandwidth.h"
#include "core/DownloadEngine.h"
#include "core/Http.h"

#include <QDateTime>
#include <QMutex>

#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace mse {

struct HttpDownloadOptions
{
    QString folder;     ///< Finished downloads.
    QString incomplete; ///< Downloads in progress.
    int parallel{3};    ///< 1 to 8.
    qint64 maxSpeed{0}; ///< Bytes per second for each download; 0 for no limit.
};

/// Queue of downloads with a few worker threads. The data goes to a file ".part", which is moved
/// at the end. An interrupted download continues where it stopped, when the server allows it
/// and the file did not change. The queue is saved in `state`.
class HttpDownloader final : public DownloadEngine
{
public:
    using OptionsProvider = std::function<HttpDownloadOptions()>;

    HttpDownloader(HttpClient& http, OptionsProvider options, QString state);
    ~HttpDownloader() override;

    [[nodiscard]] Status resumeSession() override;
    [[nodiscard]] Status add(const QUrl& link, const QString& name) override;
    [[nodiscard]] QList<Transfer> transfers() override;
    [[nodiscard]] Status pause(const QString& id) override;
    [[nodiscard]] Status resume(const QString& id) override;
    [[nodiscard]] Status remove(const QString& id) override;
    void close() override;
    /// Common speed of every file; 0 for no limit.
    void setSpeed(qint64 bytesPerSecond) { m_gate.setSpeed(bytesPerSecond); }

private:
    struct Item
    {
        Transfer transfer;
        QUrl url;
        QByteArray tag; ///< ETag or date of the file, to continue the same version.
        QString part;   ///< Path of the partial file.
        std::stop_source stop;
        bool active{false};  ///< A worker uses it.
        bool removed{false}; ///< Deleted by the user during the transfer.
    };
    using ItemPointer = std::shared_ptr<Item>;

    void work();
    void download(const ItemPointer& item);
    /// Moves the partial file to its final name.
    [[nodiscard]] Status complete(Item& item, const HttpDownloadOptions& options);
    [[nodiscard]] ItemPointer find(const QString& id) const;
    void startWorkers();
    void save() const;

    HttpClient& m_http;
    OptionsProvider m_options;
    QString m_state;
    RateGate m_gate;
    mutable std::mutex m_mutex; ///< Protects everything below.
    std::condition_variable m_wake;
    QList<ItemPointer> m_items;
    std::vector<std::jthread> m_workers;
    bool m_loaded{false};
    bool m_closing{false};
};

/// Name that is safe in any folder: no separator, no control character, no leading dot.
[[nodiscard]] QString safeFileName(const QString& name);
/// Path that does not exist yet: "book.pdf", then "book (1).pdf"...
[[nodiscard]] QString freePath(const QString& folder, const QString& name);
/// Name given by the header Content-Disposition, else by the address.
[[nodiscard]] QString fileNameOf(const HttpResponse& response);

} // namespace mse
