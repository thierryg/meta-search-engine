#include "core/Zip.h"

#include <QtEndian>

#include <algorithm>

#include <zlib.h>

namespace mse {
namespace {

constexpr quint32 kLocal = 0x04034b50;
constexpr quint32 kCentral = 0x02014b50;
constexpr quint32 kEnd = 0x06054b50;
constexpr qsizetype kLocalSize = 30;
constexpr qsizetype kCentralSize = 46;
constexpr qsizetype kEndSize = 22;
constexpr quint16 kUtf8 = 0x0800;

quint16 u16(const QByteArray& data, qsizetype at)
{
    return qFromLittleEndian<quint16>(data.constData() + at);
}

quint32 u32(const QByteArray& data, qsizetype at)
{
    return qFromLittleEndian<quint32>(data.constData() + at);
}

template <typename T> void put(QByteArray& out, T value)
{
    char bytes[sizeof(T)];
    qToLittleEndian(value, bytes);
    out.append(bytes, sizeof(T));
}

std::unexpected<Error> invalid()
{
    return fail(ErrorCode::Format, QStringLiteral("This ZIP archive is damaged or not supported"));
}

} // namespace

Result<ZipReader> ZipReader::open(QByteArray data)
{
    ZipReader zip;
    qsizetype end = data.size() - kEndSize;
    const qsizetype first = std::max<qsizetype>(0, end - 65535); // Longest comment.
    while (end >= first && u32(data, end) != kEnd) {
        --end;
    }
    if (end < first) {
        return invalid();
    }
    const int count = u16(data, end + 10);
    qsizetype at = u32(data, end + 16);
    for (int i = 0; i < count; ++i) {
        if (at + kCentralSize > data.size() || u32(data, at) != kCentral) {
            return invalid();
        }
        const qsizetype length = u16(data, at + 28);
        const qsizetype next = at + kCentralSize + length + u16(data, at + 30) + u16(data, at + 32);
        if (next > data.size()) {
            return invalid();
        }
        const QString name = QString::fromUtf8(data.mid(at + kCentralSize, length));
        if (!zip.m_entries.contains(name)) {
            zip.m_names.append(name);
        }
        zip.m_entries.insert(name, {u16(data, at + 10), (u16(data, at + 8) & 1) != 0, u32(data, at + 20), u32(data, at + 24), u32(data, at + 42)});
        at = next;
    }
    zip.m_data = std::move(data);
    return zip;
}

Result<QByteArray> ZipReader::read(const QString& name, qint64 maxBytes) const
{
    const auto it = m_entries.constFind(name);
    if (it == m_entries.cend()) {
        return fail(ErrorCode::Format, QStringLiteral("The archive does not contain %1").arg(name));
    }
    const qsizetype header = it->offset;
    if (it->encrypted || header + kLocalSize > m_data.size() || u32(m_data, header) != kLocal) {
        return invalid();
    }
    const qsizetype start = header + kLocalSize + u16(m_data, header + 26) + u16(m_data, header + 28);
    if (start + qsizetype(it->packed) > m_data.size()) {
        return invalid();
    }
    if (qint64(it->size) > maxBytes) {
        return fail(ErrorCode::Format, QStringLiteral("%1 is too large").arg(name));
    }
    if (it->method == 0) {
        return m_data.mid(start, it->packed);
    }
    if (it->method != Z_DEFLATED) {
        return invalid();
    }
    if (it->size == 0) {
        return QByteArray();
    }
    QByteArray output(qsizetype(it->size), Qt::Uninitialized);
    z_stream stream{};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
        return fail(ErrorCode::Unavailable, QStringLiteral("zlib could not start"));
    }
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(m_data.constData() + start));
    stream.avail_in = it->packed;
    stream.next_out = reinterpret_cast<Bytef*>(output.data());
    stream.avail_out = it->size;
    const int code = inflate(&stream, Z_FINISH);
    inflateEnd(&stream);
    if (code != Z_STREAM_END || stream.avail_out != 0) {
        return invalid();
    }
    return output;
}

void ZipWriter::add(const QString& name, const QByteArray& content, bool compress)
{
    const QByteArray path = name.toUtf8();
    const auto crc = quint32(crc32(0, reinterpret_cast<const Bytef*>(content.constData()), uInt(content.size())));
    QByteArray packed = content;
    if (compress) {
        // qCompress() writes 4 bytes of size, then a zlib stream: a header of 2 bytes and a checksum of 4.
        packed = qCompress(content, 9);
        packed = packed.mid(6, packed.size() - 10);
    }
    QByteArray common;
    put<quint16>(common, 20); // Version 2.0.
    put<quint16>(common, kUtf8);
    put<quint16>(common, compress ? Z_DEFLATED : 0);
    put<quint16>(common, 0);
    put<quint16>(common, 0x21); // 1980-01-01: the same book always gives the same file.
    put<quint32>(common, crc);
    put<quint32>(common, quint32(packed.size()));
    put<quint32>(common, quint32(content.size()));
    put<quint16>(common, quint16(path.size()));
    put<quint16>(common, 0);

    put<quint32>(m_directory, kCentral);
    put<quint16>(m_directory, 20);
    m_directory += common;
    m_directory += QByteArray(10, '\0');
    put<quint32>(m_directory, quint32(m_data.size()));
    m_directory += path;

    put<quint32>(m_data, kLocal);
    m_data += common + path + packed;
    ++m_count;
}

QByteArray ZipWriter::finish()
{
    const auto start = quint32(m_data.size());
    m_data += m_directory;
    put<quint32>(m_data, kEnd);
    put<quint32>(m_data, 0);
    put<quint16>(m_data, m_count);
    put<quint16>(m_data, m_count);
    put<quint32>(m_data, quint32(m_directory.size()));
    put<quint32>(m_data, start);
    put<quint16>(m_data, 0);
    return std::move(m_data);
}

} // namespace mse
