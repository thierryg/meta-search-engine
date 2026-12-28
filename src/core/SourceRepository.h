/// @file SourceRepository.h
/// Persistent collection of the sources.
#pragma once

#include "core/Source.h"

#include <QMap>

namespace mse {

/// Combines three layers, from the weakest to the strongest:
/// 1. the catalogs compiled into the program;
/// 2. the synchronized catalogs (`<data>/catalogs/*.json`);
/// 3. the sources and the choices of the user (`<config>/sources.json`).
///
/// The definitions of the user are never replaced by a synchronization. Not thread-safe.
class SourceRepository
{
public:
    SourceRepository(QString configDirectory, QString dataDirectory);

    /// Reads every layer again. Unreadable files are reported in warnings().
    void load();

    [[nodiscard]] const QList<Source>& sources() const { return m_sources; }
    [[nodiscard]] const Source* find(const QString& id) const;
    [[nodiscard]] const QStringList& warnings() const { return m_warnings; }

    [[nodiscard]] Status setEnabled(const QStringList& ids, bool enabled);
    /// Adds or replaces a source. It then belongs to the user.
    [[nodiscard]] Status save(Source source);
    /// Deletes a source of the user. A built-in one gets its original definition back.
    [[nodiscard]] Status remove(const QString& id);

    /// Stores a synchronized catalog, after its validation. Returns the number of sources.
    [[nodiscard]] Result<int> storeCatalog(const QString& name, const QByteArray& json);

private:
    [[nodiscard]] Status persist() const;
    void merge(const QList<Source>& layer);
    void combine();

    QString m_userFile;
    QString m_catalogDirectory;
    QList<Source> m_base; ///< Layers 1 and 2.
    QList<Source> m_user;
    QMap<QString, bool> m_choices; ///< Enabled state chosen by the user.
    QList<Source> m_sources;
    QStringList m_warnings;
};

} // namespace mse
