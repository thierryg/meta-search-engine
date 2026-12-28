/// @file Zip.h
/// Small reader and writer of ZIP archives, for the electronic books.
#pragma once

#include "core/Result.h"

#include <QByteArray>
#include <QHash>
#include <QStringList>

namespace mse {

/// Reads an archive in memory. Nothing is ever extracted to the disk.
class ZipReader
{
public:
    [[nodiscard]] static Result<ZipReader> open(QByteArray data);

    [[nodiscard]] const QStringList& names() const { return m_names; } ///< In the order of the archive.
    [[nodiscard]] bool contains(const QString& name) const { return m_entries.contains(name); }
    /// The size is limited, because a small archive can contain a huge file.
    [[nodiscard]] Result<QByteArray> read(const QString& name, qint64 maxBytes = 64 * 1024 * 1024) const;

private:
    struct Entry
    {
        int method;
        bool encrypted;
        quint32 packed;
        quint32 size;
        quint32 offset;
    };

    QByteArray m_data;
    QStringList m_names;
    QHash<QString, Entry> m_entries;
};

class ZipWriter
{
public:
    void add(const QString& name, const QByteArray& content, bool compress = true);
    [[nodiscard]] QByteArray finish();

private:
    QByteArray m_data;
    QByteArray m_directory;
    quint16 m_count{0};
};

} // namespace mse
