/// Books of Mobipocket and Kindle: MOBI, PRC, AZW and AZW3.
#include "core/Ebook.h"

#include <QDateTime>
#include <QMap>
#include <QRegularExpression>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>

namespace mse {
namespace {

constexpr qsizetype kRecordSize = 4096;
constexpr qint64 kMaxText = 128 * 1024 * 1024;
constexpr quint32 kNone = 0xFFFFFFFF;

/// Reads numbers without ever leaving the data. A missing number is 0.
class Bytes
{
public:
    explicit Bytes(QByteArray data) : m_data(std::move(data)) {}

    template <typename T> [[nodiscard]] T number(qsizetype at) const
    {
        return at >= 0 && at + qsizetype(sizeof(T)) <= m_data.size() ? qFromBigEndian<T>(m_data.constData() + at) : T(0);
    }
    [[nodiscard]] quint16 u16(qsizetype at) const { return number<quint16>(at); }
    [[nodiscard]] quint32 u32(qsizetype at) const { return number<quint32>(at); }
    [[nodiscard]] const QByteArray& data() const { return m_data; }

private:
    QByteArray m_data;
};

/// Compression "PalmDOC", a form of LZ77.
QByteArray unpackPalmDoc(const QByteArray& data)
{
    QByteArray out;
    out.reserve(kRecordSize);
    for (qsizetype i = 0; i < data.size();) {
        const auto c = quint8(data[i++]);
        if (c >= 1 && c <= 8) {
            out += data.mid(i, c);
            i += c;
        } else if (c < 0x80) {
            out += char(c);
        } else if (c >= 0xC0) {
            out += ' ';
            out += char(c ^ 0x80);
        } else if (i < data.size()) {
            const int pair = (c << 8 | quint8(data[i++])) & 0x3FFF;
            const qsizetype distance = pair >> 3;
            if (distance == 0 || distance > out.size()) {
                break; // Damaged record.
            }
            for (int n = (pair & 7) + 3; n > 0; --n) {
                out += out[out.size() - distance];
            }
        }
    }
    return out;
}

/// Compression "HUFF/CDIC": Huffman codes for the entries of a dictionary, themselves compressed.
class HuffmanDictionary
{
public:
    [[nodiscard]] static std::optional<HuffmanDictionary> load(const QList<QByteArray>& records)
    {
        if (records.size() < 2 || !records[0].startsWith("HUFF")) {
            return std::nullopt;
        }
        HuffmanDictionary result;
        const Bytes huff(records[0]);
        const qsizetype fast = huff.u32(8);
        const qsizetype limits = huff.u32(12);
        for (qsizetype i = 0; i < 256; ++i) {
            const quint32 value = huff.u32(fast + 4 * i);
            const int length = value & 0x1F;
            result.m_fast[size_t(i)] = {length, (value & 0x80) != 0, length ? (((quint64(value >> 8) + 1) << (32 - length)) - 1) : 0};
        }
        for (int length = 1; length <= 32; ++length) {
            const qsizetype at = limits + 8 * (length - 1);
            result.m_lowest[size_t(length)] = quint64(huff.u32(at)) << (32 - length);
            result.m_highest[size_t(length)] = ((quint64(huff.u32(at + 4)) + 1) << (32 - length)) - 1;
        }
        for (qsizetype r = 1; r < records.size(); ++r) {
            const Bytes dictionary(records[r]);
            if (!dictionary.data().startsWith("CDIC")) {
                return std::nullopt;
            }
            const quint32 bits = std::min<quint32>(dictionary.u32(12), 16);
            const qsizetype count = std::min<qsizetype>(qsizetype(1) << bits, qsizetype(dictionary.u32(8)) - result.m_entries.size());
            for (qsizetype i = 0; i < count; ++i) {
                const qsizetype at = 16 + dictionary.u16(16 + 2 * i);
                const quint16 length = dictionary.u16(at);
                result.m_entries.append({dictionary.data().mid(at + 2, length & 0x7FFF), (length & 0x8000) != 0});
            }
        }
        return result;
    }

    [[nodiscard]] QByteArray unpack(const QByteArray& data, int depth = 0)
    {
        QByteArray out;
        const Bytes bytes(data + QByteArray(8, '\0'));
        const qint64 bits = data.size() * 8;
        for (qint64 at = 0; at < bits && depth < 32 && out.size() < 1 << 20;) {
            const quint64 window = bytes.number<quint64>(at / 8) << (at % 8);
            const auto code = quint32(window >> 32);
            const auto& fast = m_fast[code >> 24];
            int length = fast.length;
            quint64 highest = fast.highest;
            if (length == 0) {
                break;
            }
            if (!fast.last) {
                while (length < 32 && code < m_lowest[size_t(length)]) {
                    ++length;
                }
                highest = m_highest[size_t(length)];
            }
            at += length;
            if (at > bits) {
                break;
            }
            const auto index = qsizetype((highest - code) >> (32 - length));
            if (index < 0 || index >= m_entries.size()) {
                break;
            }
            if (!m_entries[index].plain) {
                const QByteArray packed = m_entries[index].text;
                m_entries[index] = {QByteArray(), true}; // Against an entry that contains itself.
                m_entries[index].text = unpack(packed, depth + 1);
            }
            out += m_entries[index].text;
        }
        return out;
    }

private:
    struct Fast
    {
        int length;
        bool last;
        quint64 highest;
    };
    struct Entry
    {
        QByteArray text;
        bool plain;
    };

    std::array<Fast, 256> m_fast{};
    std::array<quint64, 33> m_lowest{};
    std::array<quint64, 33> m_highest{};
    QList<Entry> m_entries;
};

/// Length of the data that follow the text of a record, as the flags of the header announce them.
qsizetype trailingSize(const QByteArray& record, quint16 flags)
{
    qsizetype size = 0;
    for (int bit = 15; bit > 0; --bit) {
        if (!(flags & (1 << bit))) {
            continue;
        }
        quint32 value = 0; // Written backwards, 7 bits in each byte.
        for (int i = 0; i < 4 && record.size() - size - 1 - i >= 0; ++i) {
            const auto byte = quint8(record[record.size() - size - 1 - i]);
            value |= quint32(byte & 0x7F) << (7 * i);
            if (byte & 0x80) {
                break;
            }
        }
        size += value;
        if (size >= record.size()) {
            return record.size();
        }
    }
    if (flags & 1) {
        size += (quint8(record[record.size() - size - 1]) & 3) + 1;
    }
    return std::min(size, record.size());
}

QString decode(const QByteArray& text, bool utf8)
{
    if (utf8) {
        return QString::fromUtf8(text);
    }
    // Windows-1252: Latin-1, except for these 32 characters.
    static const QString special = QStringLiteral("\u20AC\uFFFD\u201A\u0192\u201E\u2026\u2020\u2021\u02C6\u2030\u0160\u2039\u0152\uFFFD\u017D\uFFFD\uFFFD\u2018\u2019\u201C\u201D\u2022\u2013"
                                                  "\u2014\u02DC\u2122\u0161\u203A\u0153\uFFFD\u017E\u0178");
    QString out = QString::fromLatin1(text);
    for (auto& c : out) {
        if (c.unicode() >= 0x80 && c.unicode() < 0xA0) {
            c = special[c.unicode() - 0x80];
        }
    }
    return out;
}

/// Adds an identifier at each place where a link "filepos" goes. The places are positions in bytes.
QByteArray markPositions(const QByteArray& text)
{
    QMap<qsizetype, bool> targets;
    for (qsizetype at = text.indexOf("filepos="); at >= 0; at = text.indexOf("filepos=", at + 8)) {
        qsizetype start = at + 8;
        while (start < text.size() && (text[start] == '"' || text[start] == '\'')) {
            ++start;
        }
        qsizetype end = start;
        while (end < text.size() && end - start < 12 && text[end] >= '0' && text[end] <= '9') {
            ++end;
        }
        targets.insert(text.mid(start, end - start).toLongLong(), true);
    }
    QByteArray out;
    qsizetype last = 0;
    for (auto it = targets.cbegin(); it != targets.cend(); ++it) {
        const qsizetype place = it.key();
        if (place <= last || place >= text.size() || text.lastIndexOf('<', place - 1) > text.lastIndexOf('>', place - 1)) {
            continue; // Inside a tag.
        }
        out += text.mid(last, place - last) + "<a id=\"filepos" + QByteArray::number(place) + "\"></a>";
        last = place;
    }
    return out + text.mid(last);
}

} // namespace

Result<Book> readMobi(const QByteArray& file)
{
    const Bytes palm(file);
    const int count = palm.u16(76);
    const QByteArray kind = file.mid(60, 8); // The second one is the older format of PalmDOC.
    if ((kind != "BOOKMOBI" && kind != "TEXtREAd") || count < 2) {
        return fail(ErrorCode::Format, QStringLiteral("This file is not a MOBI book"));
    }
    const auto record = [&](qsizetype index) {
        const qsizetype start = palm.u32(78 + 8 * index);
        const qsizetype end = index + 1 < count ? qsizetype(palm.u32(78 + 8 * (index + 1))) : file.size();
        return index >= 0 && index < count && start < end && end <= file.size() ? file.mid(start, end - start) : QByteArray();
    };
    const Bytes header(record(0));
    if (header.data().size() < 16) {
        return fail(ErrorCode::Format, QStringLiteral("This MOBI book is damaged"));
    }
    if (header.u16(12) != 0) {
        return fail(ErrorCode::Blocked, QStringLiteral("This book is protected (DRM). The protection is never removed"));
    }
    const bool mobi = header.data().mid(16, 4) == "MOBI";
    const qsizetype length = mobi ? header.u32(20) : 0;
    const bool utf8 = header.u32(28) == 65001;
    const bool kindle8 = mobi && header.u32(36) == 8;
    const quint16 flags = length >= 228 ? header.u16(242) : quint16(0);
    const qsizetype firstImage = mobi ? header.u32(108) : 0;

    std::optional<HuffmanDictionary> dictionary;
    const int compression = header.u16(0);
    if (compression == 17480) {
        QList<QByteArray> tables;
        for (qsizetype i = 0; i < std::min<qsizetype>(header.u32(116), count); ++i) {
            tables.append(record(qsizetype(header.u32(112)) + i));
        }
        dictionary = HuffmanDictionary::load(tables);
    }
    if (compression != 1 && compression != 2 && !dictionary) {
        return fail(ErrorCode::Format, QStringLiteral("The compression of this MOBI book is not supported"));
    }
    QByteArray text;
    for (int i = 1; i <= header.u16(8) && text.size() < kMaxText; ++i) {
        QByteArray part = record(i);
        if (part.isEmpty()) {
            continue;
        }
        part.chop(trailingSize(part, flags));
        text += compression == 1 ? part : compression == 2 ? unpackPalmDoc(part) : dictionary->unpack(part);
    }

    Book book;
    book.title = mobi ? decode(header.data().mid(header.u32(84), header.u32(88)), utf8) : QString::fromLatin1(file.left(32).constData());
    std::optional<quint32> cover;
    if (mobi && (header.u32(128) & 0x40)) {
        const qsizetype start = 16 + length;
        qsizetype at = start + 12;
        const quint32 items = header.data().mid(start, 4) == "EXTH" ? std::min<quint32>(header.u32(start + 8), 10000) : 0;
        for (quint32 i = 0; i < items && at + 8 <= header.data().size(); ++i) {
            const quint32 type = header.u32(at);
            const quint32 size = header.u32(at + 4);
            if (size < 8) {
                break;
            }
            const QString value = decode(header.data().mid(at + 8, size - 8), utf8);
            if (type == 100) {
                book.authors.append(value.trimmed());
            } else if (type == 503) {
                book.title = value;
            } else if (type == 524) {
                book.language = value;
            } else if (type == 201) {
                cover = header.u32(at + 8);
            }
            at += size;
        }
    }
    static const QRegularExpression entities(QStringLiteral("&amp;"));
    book.title.replace(entities, QStringLiteral("&"));

    if (kindle8) {
        // The first flow is the text; the others are the styles. The parts of a page follow each
        // other in the order of reading, so cleanHtml() only has to close what is left open.
        const Bytes flows(record(header.u32(192)));
        if (flows.data().startsWith("FDST")) {
            text = text.left(flows.u32(16));
        }
    } else {
        text = markPositions(text);
    }
    const auto imageName = [&](qsizetype index) { return QStringLiteral("image%1").arg(index); };
    const auto useImage = [&](qsizetype index) {
        const QString name = imageName(index);
        if (firstImage <= 0 || index < 0 || firstImage + index >= count) {
            return QString();
        }
        if (!book.images.contains(name)) {
            const QByteArray image = record(firstImage + index);
            const bool known = image.startsWith("\xFF\xD8") || image.startsWith("\x89PNG") || image.startsWith("GIF8") || image.startsWith("BM") || image.startsWith("RIFF");
            if (!known) {
                return QString();
            }
            book.images.insert(name, image);
        }
        return name;
    };
    const HtmlLinks links{[](const QString& link) { return link.startsWith(QLatin1String("kindle:")) ? QString() : link; },
                          [&](const QString& source) {
                              static const QRegularExpression embedded(QStringLiteral("^kindle:embed:([0-9A-Va-v]+)"));
                              const auto match = embedded.match(source);
                              // Both numbers start at 1. The one of Kindle is in base 32.
                              return useImage((match.hasMatch() ? match.captured(1).toLongLong(nullptr, 32) : source.toLongLong()) - 1);
                          }};
    static const QRegularExpression position(QStringLiteral("filepos=[\"']?0*(\\d+)[\"']?"));
    static const QRegularExpression pageBreak(QStringLiteral("<mbp:pagebreak[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression skeleton(QStringLiteral("(?=<html[\\s>])"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression heading(QStringLiteral("<h[1-4][^>]*>(.*?)</h[1-4]>"), QRegularExpression::DotMatchesEverythingOption);
    QString decoded = decode(text, utf8);
    decoded.replace(position, QStringLiteral("href=\"#filepos\\1\""));
    for (const auto& part : decoded.split(kindle8 ? skeleton : pageBreak, Qt::SkipEmptyParts)) {
        const QString html = cleanHtml(part, links);
        const bool image = html.contains(QLatin1String("<img"));
        if (!image && bookText(html).simplified().isEmpty()) {
            if (!book.chapters.isEmpty()) {
                book.chapters.last().html += html; // Only identifiers.
            }
            continue;
        }
        book.chapters.append({bookText(heading.match(html).captured(1)).simplified().left(120), html});
    }
    if (cover) {
        book.cover = useImage(*cover);
    }
    resolveAnchors(book);
    return book;
}

namespace {

template <typename T> void put(QByteArray& out, T value)
{
    char bytes[sizeof(T)];
    qToBigEndian(value, bytes);
    out.append(bytes, sizeof(T));
}

void put32(QByteArray& out, std::initializer_list<quint32> values)
{
    for (const quint32 value : values) {
        put(out, value);
    }
}

void putProperty(QByteArray& out, quint32& count, quint32 type, const QByteArray& value)
{
    if (!value.isEmpty()) {
        put32(out, {type, quint32(value.size() + 8)});
        out += value;
        ++count;
    }
}

} // namespace

/// Version 6 of the format, which every reader of the family accepts. The text is not compressed.
QByteArray writeMobi(const Book& book)
{
    QHash<QString, int> images;
    QList<QByteArray> pictures;
    for (auto it = book.images.cbegin(); it != book.images.cend(); ++it) {
        if (it->startsWith("\xFF\xD8") || it->startsWith("\x89PNG") || it->startsWith("GIF8")) {
            pictures.append(*it);
            images.insert(it.key(), int(pictures.size()));
        }
    }
    // A link is a position in the text, on 10 digits, which is only known at the end.
    static const QRegularExpression link(QStringLiteral("href=\"chapter:(\\d+)(?:#([^\"]*))?\""));
    static const QRegularExpression identifier(QStringLiteral(" id=\"([^\"]+)\""));
    static const QRegularExpression picture(QStringLiteral("<img src=\"([^\"]*)\"[^>]*/>"));
    QList<QPair<qsizetype, QString>> holes;
    QHash<QString, qsizetype> places;
    QByteArray text("<html><head><guide></guide></head><body>");
    const auto append = [&](const QString& html, qsizetype chapter) {
        qsizetype last = 0;
        static const QRegularExpression any(QStringLiteral("<[^>]*(?:href=\"chapter:| id=\"|<img)[^>]*>|<img[^>]*>"));
        for (auto it = any.globalMatch(html); it.hasNext();) {
            const auto match = it.next();
            text += QStringView(html).mid(last, match.capturedStart() - last).toUtf8();
            last = match.capturedEnd();
            QString tag = match.captured();
            if (const auto image = picture.match(tag); image.hasMatch()) {
                const int number = images.value(image.captured(1).replace(QLatin1String("&amp;"), QLatin1String("&")));
                text += number ? QStringLiteral("<img recindex=\"%1\"/>").arg(number, 5, 10, QLatin1Char('0')).toUtf8() : QByteArray();
                continue;
            }
            if (const auto id = identifier.match(tag); id.hasMatch()) {
                places.insert(QStringLiteral("%1#%2").arg(chapter).arg(id.captured(1)), text.size());
                tag.remove(id.capturedStart(), id.capturedLength());
            }
            if (const auto target = link.match(tag); target.hasMatch()) {
                const QString anchor = target.captured(2);
                text += QStringView(tag).left(target.capturedStart()).toUtf8() + "filepos=";
                holes.append({text.size(), target.captured(1) + (anchor.isEmpty() ? QString() : u'#' + anchor)});
                text += "0000000000" + QStringView(tag).mid(target.capturedEnd()).toUtf8();
            } else {
                text += tag.toUtf8();
            }
        }
        text += QStringView(html).mid(last).toUtf8();
    };
    const QString title = book.title.isEmpty() ? QStringLiteral("Book") : book.title;
    append(QStringLiteral("<h1>") + title.toHtmlEscaped() + QStringLiteral("</h1><p>") + book.authors.join(QLatin1String(", ")).toHtmlEscaped() + QStringLiteral("</p>"), -1);
    if (book.chapters.size() > 1) {
        text += "<mbp:pagebreak/>";
        for (qsizetype i = 0; i < book.chapters.size(); ++i) {
            const QString name = book.chapters[i].title.isEmpty() ? QString::number(i + 1) : book.chapters[i].title;
            append(QStringLiteral("<p><a href=\"chapter:%1\">").arg(i) + name.toHtmlEscaped() + QStringLiteral("</a></p>"), -1);
        }
    }
    for (qsizetype i = 0; i < book.chapters.size(); ++i) {
        text += "<mbp:pagebreak/>";
        places.insert(QString::number(i), text.size());
        append(book.chapters[i].html, i);
    }
    text += "</body></html>";
    for (const auto& [at, target] : holes) {
        const qsizetype place = places.value(target, places.value(target.section(u'#', 0, 0)));
        text.replace(at, 10, QByteArray::number(place).rightJustified(10, '0'));
    }

    QList<QByteArray> records{QByteArray()};
    for (qsizetype at = 0; at < text.size(); at += kRecordSize) {
        QByteArray part = text.mid(at, kRecordSize);
        // The end of a character cut in two is repeated, followed by its length.
        qsizetype end = at + part.size();
        while (end < text.size() && (quint8(text[end]) & 0xC0) == 0x80) {
            ++end;
        }
        const QByteArray rest = text.mid(at + part.size(), end - at - part.size());
        records.append(part + rest + char(rest.size()));
    }
    const auto textRecords = quint16(records.size() - 1);
    const quint32 firstImage = pictures.isEmpty() ? kNone : quint32(records.size());
    const auto firstOther = quint32(records.size());
    records += pictures;
    const auto flis = quint32(records.size());
    records.append(QByteArray::fromHex("464c4953000000080041000000000000ffffffff000100030000000300000001ffffffff"));
    QByteArray fcis = QByteArray::fromHex("4643495300000014000000100000000100000000");
    put(fcis, quint32(text.size()));
    fcis += QByteArray::fromHex("0000000000000020000000080001000100000000");
    records.append(fcis);
    records.append(QByteArray::fromHex("e98e0d0a"));

    QByteArray properties;
    quint32 count = 0;
    for (const auto& author : book.authors) {
        putProperty(properties, count, 100, author.toUtf8());
    }
    putProperty(properties, count, 503, title.toUtf8());
    putProperty(properties, count, 524, book.language.toUtf8());
    if (images.contains(book.cover)) {
        QByteArray index;
        put(index, quint32(images.value(book.cover) - 1));
        putProperty(properties, count, 201, index);
    }
    QByteArray exth("EXTH");
    put32(exth, {quint32(properties.size() + 12), count});
    exth += properties;
    exth += QByteArray((4 - exth.size() % 4) % 4, '\0');

    const QByteArray name = title.toUtf8();
    QByteArray& head = records[0];
    put<quint16>(head, 1);
    put<quint16>(head, 0);
    put(head, quint32(text.size()));
    put(head, textRecords);
    put(head, quint16(kRecordSize));
    put32(head, {0});
    head += "MOBI";
    put32(head, {232, 2, 65001, 1, 6}); // Length, book, UTF-8, identifier, version.
    head += QByteArray(40, '\xFF');
    put32(head, {firstOther, quint32(248 + exth.size()), quint32(name.size()), 9, 0, 0, 6, firstImage, 0, 0, 0, 0, 0x50});
    head += QByteArray(32, '\0');
    put32(head, {kNone, kNone, 0, 0, 0, 0, 0});
    put<quint16>(head, 1);
    put(head, quint16(flis - 1));
    put32(head, {1, flis + 1, 1, flis, 1, 0, 0, kNone, 0, kNone, kNone, 1, kNone});
    head += exth + name + QByteArray(4 - name.size() % 4 + 1024, '\0');

    QByteArray file = name.left(31);
    std::ranges::replace_if(file, [](char c) { return !std::isalnum(static_cast<unsigned char>(c)); }, '_');
    file = file.leftJustified(32, '\0');
    put<quint16>(file, 0);
    put<quint16>(file, 0);
    const quint32 date = quint32(QDateTime(QDate(2000, 1, 1), QTime(0, 0), Qt::UTC).toSecsSinceEpoch());
    put32(file, {date, date, 0, 0, 0, 0});
    file += "BOOKMOBI";
    put32(file, {quint32(records.size() * 2 - 1), 0});
    put(file, quint16(records.size()));
    qsizetype offset = file.size() + 8 * records.size() + 2;
    for (qsizetype i = 0; i < records.size(); ++i) {
        put32(file, {quint32(offset), quint32(2 * i)});
        offset += records[i].size();
    }
    put<quint16>(file, 0);
    for (const auto& each : records) {
        file += each;
    }
    return file;
}

} // namespace mse
