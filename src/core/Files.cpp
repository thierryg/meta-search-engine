#include "core/Files.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

#include <array>

#include <zlib.h>

namespace mse {

Paths Paths::standard()
{
    const auto base = [](QStandardPaths::StandardLocation location) {
        return QStandardPaths::writableLocation(location) + QStringLiteral("/meta-search-engine");
    };
    return {base(QStandardPaths::GenericConfigLocation), base(QStandardPaths::GenericDataLocation)};
}

Result<QByteArray> readFile(const QString& path, qint64 maxBytes)
{
    QFile file(path);
    if (!file.exists()) {
        return fail(ErrorCode::NotFound, QStringLiteral("%1 does not exist").arg(path));
    }
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(ErrorCode::Io, QStringLiteral("%1: %2").arg(path, file.errorString()));
    }
    if (file.size() > maxBytes) {
        return fail(ErrorCode::Format, QStringLiteral("%1 is too large").arg(path));
    }
    return file.readAll();
}

Status writeFile(const QString& path, const QByteArray& content)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        return fail(ErrorCode::Io, QStringLiteral("The directory of %1 cannot be created").arg(path));
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        file.write(content) != content.size() || !file.commit()) {
        return fail(ErrorCode::Io, QStringLiteral("%1: %2").arg(path, file.errorString()));
    }
    return {};
}

Result<QByteArray> gunzip(const QByteArray& data, qint64 maxBytes)
{
    z_stream stream{};
    if (inflateInit2(&stream, 15 + 16) != Z_OK) {
        return fail(ErrorCode::Unavailable, QStringLiteral("zlib could not start"));
    }
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.constData()));
    stream.avail_in = static_cast<uInt>(data.size());
    QByteArray output;
    std::array<char, 16384> buffer{};
    int code = Z_OK;
    while (code == Z_OK && output.size() <= maxBytes) {
        stream.next_out = reinterpret_cast<Bytef*>(buffer.data());
        stream.avail_out = static_cast<uInt>(buffer.size());
        code = inflate(&stream, Z_NO_FLUSH);
        output.append(buffer.data(), static_cast<qsizetype>(buffer.size() - stream.avail_out));
    }
    inflateEnd(&stream);
    if (code != Z_STREAM_END || output.size() > maxBytes) {
        return fail(ErrorCode::Format, QStringLiteral("Invalid gzip data"));
    }
    return output;
}

} // namespace mse
