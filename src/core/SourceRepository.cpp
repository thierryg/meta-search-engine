#include "core/SourceRepository.h"

#include "core/Files.h"

#include <QDir>
#include <QJsonDocument>
#include <QRegularExpression>

#include <algorithm>

// Resources of a static library must be registered, from outside of any namespace.
static void registerCatalog()
{
    Q_INIT_RESOURCE(catalog);
}

namespace mse {
namespace {

void upsert(QList<Source>& list, const Source& source)
{
    const auto it = std::ranges::find(list, source.id, &Source::id);
    if (it == list.end()) {
        list.append(source);
    } else {
        *it = source;
    }
}

} // namespace

SourceRepository::SourceRepository(QString configDirectory, QString dataDirectory)
    : m_userFile(std::move(configDirectory) + QStringLiteral("/sources.json")),
      m_catalogDirectory(std::move(dataDirectory) + QStringLiteral("/catalogs"))
{
}

void SourceRepository::merge(const QList<Source>& layer)
{
    for (const auto& source : layer) {
        const auto it = std::ranges::find(m_base, source.id, &Source::id);
        // A downloaded catalog cannot redirect a program or a local service of the user.
        if (it != m_base.end() && source.origin == SourceOrigin::Synchronized &&
            (it->isLocal() || it->host().isEmpty() || it->kind == SourceKind::Agent)) {
            continue;
        }
        upsert(m_base, source);
    }
}

void SourceRepository::load()
{
    registerCatalog();
    m_base.clear();
    m_user.clear();
    m_choices.clear();
    m_warnings.clear();
    const auto read = [this](const QString& path, SourceOrigin origin) -> QList<Source> {
        const auto content = readFile(path);
        const auto parsed = content ? parseCatalog(*content, origin, &m_warnings)
                                    : Result<QList<Source>>(std::unexpected(content.error()));
        if (!parsed) {
            m_warnings.append(QStringLiteral("%1: %2").arg(path, parsed.error().message));
            return {};
        }
        return *parsed;
    };
    merge(read(QStringLiteral(":/catalog/sources.json"), SourceOrigin::Builtin));
    merge(read(QStringLiteral(":/catalog/search-engines.json"), SourceOrigin::Builtin));
    merge(read(QStringLiteral(":/catalog/agents.json"), SourceOrigin::Builtin));
    const QDir directory(m_catalogDirectory);
    for (const auto& name : directory.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name)) {
        merge(read(directory.filePath(name), SourceOrigin::Synchronized));
    }
    if (QFile::exists(m_userFile)) {
        m_user = read(m_userFile, SourceOrigin::User);
        const auto content = readFile(m_userFile);
        const auto choices = QJsonDocument::fromJson(content.value_or(QByteArray()))
                                 .object()[QStringLiteral("choices")].toObject();
        for (auto it = choices.begin(); it != choices.end(); ++it) {
            m_choices[it.key()] = it.value().toBool();
        }
    }
    combine();
}

void SourceRepository::combine()
{
    m_sources = m_base;
    for (const auto& source : m_user) {
        upsert(m_sources, source);
    }
    for (auto& source : m_sources) {
        source.enabled = m_choices.value(source.id, source.enabled);
    }
    std::ranges::stable_sort(m_sources, [](const Source& a, const Source& b) {
        return a.group != b.group ? a.group < b.group : a.priority > b.priority;
    });
}

const Source* SourceRepository::find(const QString& id) const
{
    const auto it = std::ranges::find(m_sources, id, &Source::id);
    return it == m_sources.end() ? nullptr : &*it;
}

Status SourceRepository::persist() const
{
    auto root = QJsonDocument::fromJson(writeCatalog(m_user)).object();
    QJsonObject choices;
    for (auto it = m_choices.cbegin(); it != m_choices.cend(); ++it) {
        choices[it.key()] = it.value();
    }
    root[QStringLiteral("choices")] = choices;
    return writeFile(m_userFile, QJsonDocument(root).toJson());
}

Status SourceRepository::setEnabled(const QStringList& ids, bool enabled)
{
    for (const auto& id : ids) {
        m_choices[id] = enabled;
    }
    combine();
    return persist();
}

Status SourceRepository::save(Source source)
{
    source.origin = SourceOrigin::User;
    if (const auto valid = validateSource(source); !valid) {
        return valid;
    }
    m_choices.remove(source.id);
    upsert(m_user, source);
    combine();
    return persist();
}

Status SourceRepository::remove(const QString& id)
{
    if (m_user.removeIf([&id](const Source& source) { return source.id == id; }) == 0) {
        return fail(ErrorCode::NotFound, QStringLiteral("Only your own sources can be deleted"));
    }
    m_choices.remove(id);
    combine();
    return persist();
}

Result<int> SourceRepository::storeCatalog(const QString& name, const QByteArray& json)
{
    static const QRegularExpression safe(QStringLiteral("^[a-z0-9][a-z0-9._-]*$"));
    if (!safe.match(name).hasMatch()) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("Invalid catalog name"));
    }
    const auto parsed = parseCatalog(json, SourceOrigin::Synchronized);
    if (!parsed) {
        return std::unexpected(parsed.error());
    }
    if (parsed->isEmpty()) { // Never replace a useful catalog with an empty one.
        return fail(ErrorCode::Format, QStringLiteral("The catalog contains no usable source"));
    }
    const QString path = QStringLiteral("%1/%2.json").arg(m_catalogDirectory, name);
    if (const auto written = writeFile(path, json); !written) {
        return std::unexpected(written.error());
    }
    load();
    return int(parsed->size());
}

} // namespace mse
