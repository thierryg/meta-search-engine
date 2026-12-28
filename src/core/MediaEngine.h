/// @file MediaEngine.h
/// Downloads of the audio and video pages, with the program generic-video-downloader.
#pragma once

#include "core/DownloadEngine.h"

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace mse {

struct MediaOptions
{
    bool allowed{true};  ///< False when everything must go through Tor, which this program does not use.
    QString program;     ///< Path, or empty to look for it.
    QString folder;      ///< Finished downloads.
    QString incomplete;  ///< Downloads in progress.
    QString content;     ///< auto, audio or video.
    QString audioFormat{QStringLiteral("mp3")};
    QString videoFormat{QStringLiteral("mp4")};
    QString quality{QStringLiteral("best")};
};

/// Page of a site that plays audio or video, which this engine can download.
[[nodiscard]] bool isMediaPage(const QUrl& url);
/// The page only contains audio.
[[nodiscard]] bool isAudioPage(const QUrl& url);
/// Path of the program, or empty when it is not installed.
[[nodiscard]] QString findMediaProgram(const QString& chosen);
/// Arguments of the program. The address comes last.
[[nodiscard]] QStringList mediaArguments(const QUrl& page, const MediaOptions& options, const QString& directory);

/// Runs the separate program, one page after the other, in a private folder. A complete file then
/// moves to the folder of the downloads. The protection of a content is never removed.
class MediaEngine final : public DownloadEngine
{
public:
    using OptionsProvider = std::function<MediaOptions()>;

    MediaEngine(OptionsProvider options, QString state);
    ~MediaEngine() override;

    [[nodiscard]] Status resumeSession() override;
    [[nodiscard]] Status add(const QUrl& link, const QString& name) override;
    [[nodiscard]] QList<Transfer> transfers() override;
    [[nodiscard]] Status pause(const QString& id) override;
    [[nodiscard]] Status resume(const QString& id) override;
    [[nodiscard]] Status remove(const QString& id) override;
    void close() override;

private:
    struct Item
    {
        Transfer transfer;
        QUrl url;
        QString directory; ///< Private folder of the partial files.
        std::stop_source stop;
        bool active{false};
        bool removed{false};
    };
    using ItemPointer = std::shared_ptr<Item>;

    void work(const std::stop_token& closing);
    [[nodiscard]] Status download(const ItemPointer& item, const std::stop_token& stop);
    [[nodiscard]] Result<QString> collect(const Item& item, const MediaOptions& options) const;
    [[nodiscard]] ItemPointer find(const QString& id) const;
    void save() const;

    OptionsProvider m_options;
    QString m_state;
    mutable std::mutex m_mutex; ///< Protects everything below.
    std::condition_variable_any m_wake;
    QList<ItemPointer> m_items;
    bool m_loaded{false};
    std::jthread m_worker;
};

} // namespace mse
