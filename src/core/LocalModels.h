/// @file LocalModels.h
/// Language models that run on this computer, inside the program.
#pragma once

#include "core/Http.h"
#include "core/LanguageModel.h"

#include <QMutex>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

namespace mse {

/// Access to the library that runs the models (Adapter pattern), replaced in the tests.
class LlmBackend
{
public:
    LlmBackend() = default;
    LlmBackend(const LlmBackend&) = delete;
    LlmBackend& operator=(const LlmBackend&) = delete;
    virtual ~LlmBackend() = default;

    /// Replaces the model in memory. `threads` is 0 for an automatic choice.
    [[nodiscard]] virtual Status load(const QString& path, int threads) = 0;
    virtual void unload() = 0;
    /// Answers one question. An empty grammar allows any text.
    [[nodiscard]] virtual Result<QString> generate(const QString& system, const QString& user, const QString& grammar, int maxTokens,
                                                   const std::stop_token& stop) = 0;
};

/// Backend of the integrated llama.cpp. Null when the program was compiled without it.
[[nodiscard]] std::unique_ptr<LlmBackend> createLlmBackend();

/// Model file that the program can download.
struct LocalModel
{
    QString id;
    QString name;
    QString description;
    QString license;
    QUrl url;
    QByteArray sha256;
    qint64 size{0};
    int memoryMiB{0}; ///< Approximate use of the memory.
    bool recommended{false};
    bool ranks{false}; ///< Good enough to choose the best results, and not only to read a sentence.
};

/// Models of the catalog, with verified files.
[[nodiscard]] const QList<LocalModel>& modelCatalog();

/// Downloads the models, keeps one of them in memory, and asks it the questions one by one.
/// Thread-safe.
class LocalModels
{
public:
    LocalModels(std::unique_ptr<LlmBackend> backend, HttpClient& http, QString directory, QList<LocalModel> catalog = modelCatalog());
    ~LocalModels();
    LocalModels(const LocalModels&) = delete;
    LocalModels& operator=(const LocalModels&) = delete;

    /// False when the program was compiled without the engine.
    [[nodiscard]] bool isAvailable() const { return m_backend != nullptr; }
    [[nodiscard]] QString directory() const { return m_directory; }
    /// The catalog, then the other GGUF files that the user copied to the directory.
    [[nodiscard]] QList<LocalModel> models() const;
    [[nodiscard]] bool isInstalled(const QString& id) const;
    /// GGUF files behind an address of huggingface.co: a page, a file, or only "owner/name". Slow.
    /// The site gives the size and the SHA-256 of each file, so the download can be verified.
    [[nodiscard]] Result<QList<LocalModel>> find(const QString& address, std::stop_token stop = {}) const;
    /// The wanted model when it is installed, else the first installed one. Empty without any.
    [[nodiscard]] QString choose(const QString& wanted) const;

    using Progress = std::function<void(qint64 done, qint64 total)>;
    /// Downloads one model, verifies it, and continues an interrupted download. Slow.
    [[nodiscard]] Status download(const LocalModel& model, const Progress& progress = {}, std::stop_token stop = {});
    /// The same, for a model of the catalog.
    [[nodiscard]] Status download(const QString& id, const Progress& progress = {}, std::stop_token stop = {});
    [[nodiscard]] Status remove(const QString& id);

    /// Loads the model when it is needed. Waits for the end of the previous question.
    [[nodiscard]] Result<ModelAnswer> ask(const QString& id, const ModelRequest& request, int threads = 0, std::stop_token stop = {});
    /// Frees the memory when the model was not used for this time. Does not wait for an answer.
    void unloadIdle(std::chrono::seconds idle);
    /// Model in memory; empty when there is none.
    [[nodiscard]] QString loaded() const;

private:
    [[nodiscard]] QString pathOf(const QString& id) const;

    std::unique_ptr<LlmBackend> m_backend;
    HttpClient& m_http;
    QString m_directory;
    const QList<LocalModel> m_catalog;
    std::timed_mutex m_working; ///< Held during a question and a change of model.
    mutable QMutex m_mutex;     ///< Protects the members below.
    QString m_loaded;
    std::chrono::steady_clock::time_point m_lastUse;
    QStringList m_downloading;
};

} // namespace mse
