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

/// Parts of an address of huggingface.co. Everything is checked, because it becomes another address.
struct Repository
{
    QString name; ///< "owner/name"
    QString revision;
    QString file; ///< Empty for every file.
};

std::optional<Repository> repositoryOf(const QString& address)
{
    static const QRegularExpression name(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]*/[A-Za-z0-9][A-Za-z0-9._-]*$"));
    static const QRegularExpression revision(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]*$"));
    QString text = address.trimmed();
    if (name.match(text).hasMatch() && !text.startsWith(QLatin1String("huggingface.co/")) && !text.startsWith(QLatin1String("hf.co/"))) {
        return Repository{text, QStringLiteral("main"), {}};
    }
    if (!text.contains(QLatin1String("://"))) {
        text.prepend(QStringLiteral("https://"));
    }
    const QUrl url(text);
    const QString host = url.host();
    if (url.scheme() != QLatin1String("https") || (host != QLatin1String("huggingface.co") && host != QLatin1String("www.huggingface.co") && host != QLatin1String("hf.co"))) {
        return std::nullopt;
    }
    const QStringList parts = url.path().split(u'/', Qt::SkipEmptyParts);
    Repository found{parts.mid(0, 2).join(u'/'), QStringLiteral("main"), {}};
    if (!name.match(found.name).hasMatch()) {
        return std::nullopt;
    }
    if (parts.size() > 3 && (parts[2] == QLatin1String("blob") || parts[2] == QLatin1String("resolve") || parts[2] == QLatin1String("tree"))) {
        found.revision = parts[3];
        found.file = parts[2] == QLatin1String("tree") ? QString() : parts.mid(4).join(u'/');
    }
    return revision.match(found.revision).hasMatch() ? std::optional(found) : std::nullopt;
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

Result<QList<LocalModel>> LocalModels::find(const QString& address, std::stop_token stop) const
{
    const auto repository = repositoryOf(address);
    if (!repository) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("Give the address of a model on huggingface.co, or its name, such as owner/model-GGUF"));
    }
    HttpRequest request;
    request.url = QUrl(QStringLiteral("https://huggingface.co/api/models/%1/revision/%2?blobs=true").arg(repository->name, repository->revision));
    request.maxBytes = 8 * 1024 * 1024;
    request.timeout = std::chrono::seconds(30);
    const auto response = m_http.send(request, std::move(stop));
    if (response && (response->status == 401 || response->status == 404)) { // The site does not tell them apart.
        return fail(ErrorCode::NotFound, QStringLiteral("This model does not exist, or it is not public"));
    }
    if (const auto accepted = checkStatus(response, request); !accepted) {
        return std::unexpected(accepted.error());
    }
    const auto root = QJsonDocument::fromJson(response->body).object();
    if (const auto gated = root[QStringLiteral("gated")]; gated.isString() || gated.toBool()) {
        return fail(ErrorCode::Auth, QStringLiteral("The author of this model asks for an account: download it with the browser, then copy it to the folder of the models"));
    }
    // The exact version, so that the file cannot change between this list and the download.
    static const QRegularExpression commit(QStringLiteral("^[0-9a-f]{40}$"));
    static const QRegularExpression checksum(QStringLiteral("^[0-9a-f]{64}$"));
    static const QRegularExpression part(QStringLiteral("-\\d{5}-of-\\d{5}$"));
    const QString version = root[QStringLiteral("sha")].toString();
    if (!commit.match(version).hasMatch()) {
        return fail(ErrorCode::Format, QStringLiteral("The answer of huggingface.co is not understood"));
    }
    QList<LocalModel> list;
    for (const auto& item : root[QStringLiteral("siblings")].toArray()) {
        const QString path = item[QStringLiteral("rfilename")].toString();
        const auto stored = item[QStringLiteral("lfs")];
        const QString sha256 = stored[QStringLiteral("sha256")].toString();
        const qint64 size = stored[QStringLiteral("size")].toInteger();
        if (!path.endsWith(QLatin1String(".gguf")) || (!repository->file.isEmpty() && path != repository->file) || !checksum.match(sha256).hasMatch() || size <= 0) {
            continue;
        }
        const QString id = path.section(u'/', -1).chopped(5);
        // A part of a model, or the eyes of a model that reads images, does not work alone.
        if (!isSafeName(id) || part.match(id).hasMatch() || id.contains(QLatin1String("mmproj"), Qt::CaseInsensitive)) {
            continue;
        }
        const auto known = std::ranges::find(m_catalog, sha256.toLatin1(), &LocalModel::sha256);
        if (known != m_catalog.end()) {
            list.append(*known);
            continue;
        }
        LocalModel model;
        model.id = model.name = id;
        model.description = repository->name;
        model.license = root[QStringLiteral("cardData")][QStringLiteral("license")].toString();
        model.url.setScheme(QStringLiteral("https"));
        model.url.setHost(QStringLiteral("huggingface.co"));
        model.url.setPath(u'/' + repository->name + QStringLiteral("/resolve/") + version + u'/' + path);
        model.sha256 = sha256.toLatin1();
        model.size = size;
        model.memoryMiB = int(size / 1048576 * 5 / 4 + 300); // With the memory of the conversation.
        model.ranks = size > kLargeModel;
        list.append(model);
    }
    if (list.isEmpty()) {
        return fail(ErrorCode::NotFound, QStringLiteral("No usable file in the format GGUF at this address"));
    }
    return list;
}

Status LocalModels::download(const QString& id, const Progress& progress, std::stop_token stop)
{
    const auto model = std::ranges::find(m_catalog, id, &LocalModel::id);
    return model == m_catalog.end() ? fail(ErrorCode::NotFound, QStringLiteral("Unknown model: %1").arg(id)) : download(*model, progress, std::move(stop));
}

Status LocalModels::download(const LocalModel& wanted, const Progress& progress, std::stop_token stop)
{
    const auto* model = &wanted;
    const QString id = wanted.id;
    if (!isSafeName(id) || wanted.url.scheme() != QLatin1String("https") || wanted.size <= 0) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("Unknown model: %1").arg(id));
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
