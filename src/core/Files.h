/// @file Files.h
/// Locations of the application and safe file operations.
#pragma once

#include "core/Result.h"

#include <QByteArray>

namespace mse {

/// Directories of the application, following the XDG specification.
struct Paths
{
    QString config;
    QString data;

    [[nodiscard]] static Paths standard();
};

[[nodiscard]] Result<QByteArray> readFile(const QString& path, qint64 maxBytes = 32 * 1024 * 1024);
/// Replaces a file atomically, with mode 0600. Creates the directory when needed.
[[nodiscard]] Status writeFile(const QString& path, const QByteArray& content);
/// Decompresses gzip data, up to a maximum size.
[[nodiscard]] Result<QByteArray> gunzip(const QByteArray& data, qint64 maxBytes = 32 * 1024 * 1024);

} // namespace mse
