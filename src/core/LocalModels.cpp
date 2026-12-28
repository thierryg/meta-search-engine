#include "core/LocalModels.h"

#include "core/Files.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStorageInfo>

#include <algorithm>

static void registerCatalog()
{
    Q_INIT_RESOURCE(catalog);
}

namespace mse {
namespace {

constexpr qint64 kLargeModel = 2'200'000'000; ///< About 4 billion parameters.
constexpr qint64 kFreeSpaceMargin = 500'000'000;

bool isSafeName(const QString& id)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,120}$"));
    return pattern.match(id).hasMatch();
}

} // namespace

const QList<LocalModel>& modelCatalog()
{
    static const QList<LocalModel> models = [] {
        registerCatalog();
        QList<LocalModel> list;
        const auto root = QJsonDocument::fromJson(readFile(QStringLiteral(":/catalog/models.json")).value_or(QByteArray())).object();
        for (const auto& item : root[QStringLiteral("models")].toArray()) {
            list.append({item[QStringLiteral("id")].toString(), item[QStringLiteral("name")].toString(), item[QStringLiteral("description")].toString(),
                         item[QStringLiteral("license")].toString(), QUrl(item[QStringLiteral("url")].toString()),
                         item[QStringLiteral("sha256")].toString().toLatin1(), item[QStringLiteral("size")].toInteger(),
                         item[QStringLiteral("memoryMiB")].toInt(), item[QStringLiteral("recommended")].toBool(), item[QStringLiteral("ranks")].toBool()});
        }
        return list;
    }();
    return models;
}

LocalModels::LocalModels(std::unique_ptr<LlmBackend> backend, HttpClient& http, QString directory, QList<LocalModel> catalog)
    : m_backend(std::move(backend)), m_http(http), m_directory(std::move(directory)), m_catalog(std::move(catalog))
{
}

LocalModels::~LocalModels() = default;

QString LocalModels::pathOf(const QString& id) const
{
    return m_directory + u'/' + id + QStringLiteral(".gguf");
}

QList<LocalModel> LocalModels::models() const
{
    QList<LocalModel> list = m_catalog;
    const QDir directory(m_directory);
    for (const auto& file : directory.entryInfoList({QStringLiteral("*.gguf")}, QDir::Files, QDir::Name)) {
        const QString id = file.completeBaseName();
        if (isSafeName(id) && std::ranges::find(list, id, &LocalModel::id) == list.end()) {
            LocalModel model;
            model.id = model.name = id;
            model.size = file.size();
            model.memoryMiB = int(file.size() / 1048576);
            model.ranks = file.size() > kLargeModel;
            list.append(model);
        }
    }
    return list;
}

bool LocalModels::isInstalled(const QString& id) const
{
    return isSafeName(id) && QFile::exists(pathOf(id));
}

QString LocalModels::choose(const QString& wanted) const
{
    if (isInstalled(wanted)) {
        return wanted;
    }
    const auto list = models();
    const auto it = std::ranges::find_if(list, [this](const LocalModel& model) { return isInstalled(model.id); });
    return it == list.end() ? QString() : it->id;
}

Status LocalModels::download(const QString& id, const Progress& progress, std::stop_token stop)
{
    const auto model = std::ranges::find(m_catalog, id, &LocalModel::id);
    if (model == m_catalog.end()) {
        return fail(ErrorCode::NotFound, QStringLiteral("Unknown model: %1").arg(id));
    }
    if (isInstalled(id)) {
        return {};
    }
    {
        const QMutexLocker lock(&m_mutex);
        if (m_downloading.contains(id)) {
            return fail(ErrorCode::Unavailable, QStringLiteral("This model is already being downloaded"));
        }
        m_downloading.append(id);
    }
    const auto finished = qScopeGuard([&] {
        const QMutexLocker lock(&m_mutex);
        m_downloading.removeAll(id);
    });
    if (!QDir().mkpath(m_directory)) {
        return fail(ErrorCode::Io, QStringLiteral("Cannot create the folder %1").arg(m_directory));
    }
    QFile file(pathOf(id) + QStringLiteral(".part"));
    if (!file.open(QIODevice::ReadWrite)) {
        return fail(ErrorCode::Io, file.errorString());
    }
    if (QStorageInfo(m_directory).bytesAvailable() < model->size - file.size() + kFreeSpaceMargin) {
        return fail(ErrorCode::Io, QStringLiteral("Not enough free space for this model"));
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (file.size() >= model->size) { // Complete but refused: starts again.
        file.resize(0);
    }
    hash.addData(&file); // The part of an interrupted download.
    bool full = true;
    HttpRequest request;
    request.url = model->url;
    request.timeout = std::chrono::seconds(60);
    if (file.size() > 0) {
        request.headers["Range"] = "bytes=" + QByteArray::number(file.size()) + '-';
    }
    bool begun = false;
    request.receiver = [&](const HttpResponse& head, const char* data, qsizetype size) {
        if (!std::exchange(begun, true) && head.status != 206 && file.size() > 0) { // The server sends everything.
            file.resize(0);
            file.seek(0);
            hash.reset();
        }
        full = file.pos() + size <= model->size && file.write(data, size) == size;
        hash.addData(data, size);
        if (progress) {
            progress(file.pos(), model->size);
        }
        return full;
    };
    const auto response = m_http.fetch(request, std::move(stop));
    if (!full) {
        return fail(ErrorCode::Io, file.error() == QFileDevice::NoError ? QStringLiteral("The file of the model has a wrong size") : file.errorString());
    }
    if (!response) {
        return std::unexpected(response.error());
    }
    if (!file.flush() || hash.result().toHex() != model->sha256) {
        file.remove();
        return fail(ErrorCode::Blocked, QStringLiteral("The file of the model is not the expected one (wrong checksum)"));
    }
    return file.rename(pathOf(id)) ? Status{} : fail(ErrorCode::Io, file.errorString());
}

Status LocalModels::remove(const QString& id)
{
    if (!isSafeName(id)) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("Unknown model: %1").arg(id));
    }
    if (loaded() == id) {
        const std::lock_guard working(m_working);
        m_backend->unload();
        const QMutexLocker lock(&m_mutex);
        m_loaded.clear();
    }
    QFile::remove(pathOf(id) + QStringLiteral(".part"));
    QFile file(pathOf(id));
    return !file.exists() || file.remove() ? Status{} : fail(ErrorCode::Io, file.errorString());
}

Result<ModelAnswer> LocalModels::ask(const QString& id, const ModelRequest& request, int threads, std::stop_token stop)
{
    if (!m_backend) {
        return fail(ErrorCode::Unavailable, QStringLiteral("This program was compiled without the local language models"));
    }
    if (!isInstalled(id)) {
        return fail(ErrorCode::NotFound, QStringLiteral("No language model is installed"));
    }
    std::unique_lock working(m_working, std::defer_lock);
    while (!working.try_lock_for(std::chrono::milliseconds(100))) {
        if (stop.stop_requested()) {
            return fail(ErrorCode::Cancelled, QStringLiteral("The question was cancelled"));
        }
    }
    if (loaded() != id) {
        const auto done = m_backend->load(pathOf(id), threads);
        const QMutexLocker lock(&m_mutex);
        m_loaded = done ? id : QString();
        if (!done) {
            return std::unexpected(done.error());
        }
    }
    const auto text = m_backend->generate(request.system, request.user, request.schema.isEmpty() ? QString() : grammarOf(request.schema), request.maxTokens, stop);
    {
        const QMutexLocker lock(&m_mutex);
        m_lastUse = std::chrono::steady_clock::now();
    }
    if (!text) {
        return std::unexpected(text.error());
    }
    ModelAnswer answer;
    answer.text = *text;
    return answer;
}

void LocalModels::unloadIdle(std::chrono::seconds idle)
{
    const std::unique_lock working(m_working, std::try_to_lock);
    if (!working.owns_lock()) {
        return;
    }
    const QMutexLocker lock(&m_mutex);
    if (!m_loaded.isEmpty() && std::chrono::steady_clock::now() - m_lastUse >= idle) {
        m_backend->unload();
        m_loaded.clear();
    }
}

QString LocalModels::loaded() const
{
    const QMutexLocker lock(&m_mutex);
    return m_loaded;
}

} // namespace mse
