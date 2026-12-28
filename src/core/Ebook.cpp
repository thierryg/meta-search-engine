#include "core/Ebook.h"

#include "core/Zip.h"

#include <QCollator>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>
#include <QUrl>
#include <QXmlStreamReader>

#include <algorithm>

namespace mse {
namespace {

constexpr qsizetype kMaxDepth = 200;
constexpr int kMaxChapters = 5000;

/// Names of the characters 160 to 255 in HTML.
constexpr char kLatinNames[] =
    "nbsp iexcl cent pound curren yen brvbar sect uml copy ordf laquo not shy reg macr deg plusmn sup2 sup3 acute micro para middot cedil sup1 ordm raquo "
    "frac14 frac12 frac34 iquest Agrave Aacute Acirc Atilde Auml Aring AElig Ccedil Egrave Eacute Ecirc Euml Igrave Iacute Icirc Iuml ETH Ntilde Ograve "
    "Oacute Ocirc Otilde Ouml times Oslash Ugrave Uacute Ucirc Uuml Yacute THORN szlig agrave aacute acirc atilde auml aring aelig ccedil egrave eacute "
    "ecirc euml igrave iacute icirc iuml eth ntilde ograve oacute ocirc otilde ouml divide oslash ugrave uacute ucirc uuml yacute thorn yuml";

QString decodeEntity(const QString& name)
{
    static const QHash<QString, char32_t> names = [] {
        QHash<QString, char32_t> map{{QStringLiteral("amp"), U'&'}, {QStringLiteral("lt"), U'<'}, {QStringLiteral("gt"), U'>'}, {QStringLiteral("quot"), U'"'},
                                     {QStringLiteral("apos"), U'\''}, {QStringLiteral("ndash"), U'\u2013'}, {QStringLiteral("mdash"), U'\u2014'},
                                     {QStringLiteral("lsquo"), U'\u2018'}, {QStringLiteral("rsquo"), U'\u2019'}, {QStringLiteral("sbquo"), U'\u201A'},
                                     {QStringLiteral("ldquo"), U'\u201C'}, {QStringLiteral("rdquo"), U'\u201D'}, {QStringLiteral("bdquo"), U'\u201E'},
                                     {QStringLiteral("hellip"), U'\u2026'}, {QStringLiteral("bull"), U'\u2022'}, {QStringLiteral("dagger"), U'\u2020'},
                                     {QStringLiteral("euro"), U'\u20AC'}, {QStringLiteral("trade"), U'\u2122'}, {QStringLiteral("oelig"), U'\u0153'},
                                     {QStringLiteral("OElig"), U'\u0152'}, {QStringLiteral("Yuml"), U'\u0178'}, {QStringLiteral("thinsp"), U'\u2009'},
                                     {QStringLiteral("ensp"), U'\u2002'}, {QStringLiteral("emsp"), U'\u2003'}, {QStringLiteral("lsaquo"), U'\u2039'},
                                     {QStringLiteral("rsaquo"), U'\u203A'}, {QStringLiteral("minus"), U'\u2212'}, {QStringLiteral("prime"), U'\u2032'}};
        char32_t code = 160;
        for (const auto& each : QString::fromLatin1(kLatinNames).split(u' ')) {
            map.insert(each, code++);
        }
        return map;
    }();
    char32_t code = names.value(name);
    if (name.startsWith(u'#')) {
        const bool hexadecimal = name.size() > 1 && name[1].toLower() == u'x';
        code = hexadecimal ? name.mid(2).toUInt(nullptr, 16) : name.mid(1).toUInt();
        const bool valid = (code >= 32 && code < 0xD800) || (code > 0xDFFF && code < 0xFFFE) || (code >= 0x10000 && code <= 0x10FFFF) || code == 9 || code == 10;
        if (!valid) {
            return QString(QChar::ReplacementCharacter);
        }
    }
    return code ? QString::fromUcs4(&code, 1) : QString();
}

QString decodeText(const QString& text)
{
    if (!text.contains(u'&')) {
        return text;
    }
    static const QRegularExpression entity(QStringLiteral("&(#?\\w{1,10});?"));
    QString out;
    qsizetype last = 0;
    for (auto it = entity.globalMatch(text); it.hasNext();) {
        const auto match = it.next();
        const QString value = decodeEntity(match.captured(1));
        out += QStringView(text).mid(last, match.capturedStart() - last);
        out += value.isEmpty() ? match.captured() : value;
        last = match.capturedEnd();
    }
    return out + text.mid(last);
}

/// Escapes a text, without the control characters that XML refuses.
QString escape(QString text)
{
    text.removeIf([](QChar c) { return (c.unicode() < 32 && c != u'\n' && c != u'\t') || c.unicode() >= 0xFFFE; });
    return text.toHtmlEscaped();
}

QString attributeOf(const QString& tag, const QString& name)
{
    static const QRegularExpression attribute(QStringLiteral("([\\w:-]+)\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s\"'>]+))"));
    for (auto it = attribute.globalMatch(tag); it.hasNext();) {
        const auto match = it.next();
        if (match.captured(1).compare(name, Qt::CaseInsensitive) == 0) {
            return decodeText(match.captured(2) + match.captured(3) + match.captured(4));
        }
    }
    return {};
}

/// Decodes a text from its mark, its declaration, or its content.
QString decodeBytes(const QByteArray& data)
{
    const QString marked = data.startsWith("\xFF\xFE") || data.startsWith("\xFE\xFF") ? QStringDecoder(QStringDecoder::Utf16).decode(data) : QString();
    if (!marked.isEmpty()) {
        return marked;
    }
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString text = utf8.decode(data);
    return utf8.hasError() ? QString::fromLatin1(data) : text;
}

QString firstHeading(const QString& html)
{
    static const QRegularExpression heading(QStringLiteral("<h([1-4])[^>]*>(.*?)</h\\1>"), QRegularExpression::DotMatchesEverythingOption);
    return bookText(heading.match(html).captured(2)).simplified().left(120);
}

/// Adds a chapter when it contains something.
void addChapter(Book& book, const QString& title, const QString& html)
{
    if (book.chapters.size() < kMaxChapters && (!bookText(html).simplified().isEmpty() || html.contains(QLatin1String("<img")))) {
        QString name = title.simplified().left(120);
        name = name.isEmpty() ? firstHeading(html) : name;
        book.chapters.append({name, html});
    }
}

// --- EPUB ---

struct EpubItem
{
    QString path;
    QString type;
    QString properties;
};

QString resolvePath(const QString& base, const QString& relative)
{
    const QString path = QUrl::fromPercentEncoding(relative.section(u'#', 0, 0).toUtf8());
    return path.isEmpty() ? base : QDir::cleanPath(QFileInfo(base).path() + u'/' + path);
}

/// The fonts can be hidden with a public method, which is not a protection of the book.
bool isProtected(const ZipReader& zip)
{
    const auto file = zip.read(QStringLiteral("META-INF/encryption.xml"));
    if (!file) {
        return false;
    }
    QXmlStreamReader xml(*file);
    while (!xml.atEnd()) {
        if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == QLatin1String("EncryptionMethod")) {
            const auto method = xml.attributes().value(QLatin1String("Algorithm"));
            if (method != QLatin1String("http://www.idpf.org/2008/embedding") && method != QLatin1String("http://ns.adobe.com/pdf/enc#RC")) {
                return true;
            }
        }
    }
    return false;
}

/// Titles of the chapters, from the table of contents of EPUB 2 or EPUB 3.
QHash<QString, QString> tableOfContents(const ZipReader& zip, const QHash<QString, EpubItem>& items)
{
    QHash<QString, QString> titles;
    for (const auto& item : items) {
        const bool navigation = item.properties.split(u' ').contains(QLatin1String("nav"));
        if (!navigation && item.type != QLatin1String("application/x-dtbncx+xml")) {
            continue;
        }
        const QString text = decodeBytes(zip.read(item.path).value_or(QByteArray()));
        static const QRegularExpression link(QStringLiteral("<a\\s([^>]*)>(.*?)</a>"), QRegularExpression::DotMatchesEverythingOption);
        static const QRegularExpression point(QStringLiteral("<(?:\\w+:)?text>(.*?)</(?:\\w+:)?text>.*?<(?:\\w+:)?content\\s([^>]*)>"), QRegularExpression::DotMatchesEverythingOption);
        for (auto it = (navigation ? link : point).globalMatch(text); it.hasNext();) {
            const auto match = it.next();
            const QString target = attributeOf(match.captured(navigation ? 1 : 2), navigation ? QStringLiteral("href") : QStringLiteral("src"));
            const QString path = resolvePath(item.path, target);
            if (!titles.contains(path)) {
                titles.insert(path, bookText(match.captured(navigation ? 2 : 1)));
            }
        }
    }
    return titles;
}

Result<Book> readEpub(const QByteArray& data)
{
    const auto zip = ZipReader::open(data);
    if (!zip) {
        return std::unexpected(zip.error());
    }
    if (isProtected(*zip)) {
        return fail(ErrorCode::Blocked, QStringLiteral("This book is protected (DRM). The protection is never removed"));
    }
    QString package;
    QXmlStreamReader container(zip->read(QStringLiteral("META-INF/container.xml")).value_or(QByteArray()));
    while (!container.atEnd() && package.isEmpty()) {
        if (container.readNext() == QXmlStreamReader::StartElement && container.name() == QLatin1String("rootfile")) {
            package = container.attributes().value(QLatin1String("full-path")).toString();
        }
    }
    const auto content = zip->read(package);
    if (!content) {
        return fail(ErrorCode::Format, QStringLiteral("This file is not an EPUB book"));
    }
    Book book;
    QHash<QString, EpubItem> items;
    QStringList spine;
    QString coverId;
    QXmlStreamReader xml(*content);
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement) {
            continue;
        }
        const auto attributes = xml.attributes();
        const auto value = [&attributes](const char* name) { return attributes.value(QLatin1String(name)).toString(); };
        const QString name = xml.name().toString();
        if (name == QLatin1String("item")) {
            items.insert(value("id"), {resolvePath(package, value("href")), value("media-type"), value("properties")});
        } else if (name == QLatin1String("itemref")) {
            spine.append(value("idref"));
        } else if (name == QLatin1String("meta") && value("name") == QLatin1String("cover")) {
            coverId = value("content");
        } else if (name == QLatin1String("title") && book.title.isEmpty()) {
            book.title = xml.readElementText(QXmlStreamReader::IncludeChildElements).simplified();
        } else if (name == QLatin1String("creator")) {
            book.authors.append(xml.readElementText(QXmlStreamReader::IncludeChildElements).simplified());
        } else if (name == QLatin1String("language") && book.language.isEmpty()) {
            book.language = xml.readElementText(QXmlStreamReader::IncludeChildElements).simplified();
        }
    }
    for (auto it = items.cbegin(); it != items.cend(); ++it) {
        if (it->type.startsWith(QLatin1String("image/"))) {
            if (auto image = zip->read(it->path)) {
                book.images.insert(it->path, std::move(*image));
                if (it.key() == coverId || it->properties.contains(QLatin1String("cover-image"))) {
                    book.cover = it->path;
                }
            }
        }
    }
    const auto titles = tableOfContents(*zip, items);
    QHash<QString, qsizetype> numbers;
    struct Page
    {
        QString path;
        QString html;
    };
    QList<Page> pages;
    for (const auto& id : spine) {
        const auto item = items.value(id);
        const auto page = zip->read(item.path);
        if (page && !numbers.contains(item.path) && pages.size() < kMaxChapters) {
            numbers.insert(item.path, pages.size());
            pages.append({item.path, decodeBytes(*page)});
        }
    }
    for (const auto& page : pages) {
        const HtmlLinks links{[&](const QString& target) {
                                  if (!QUrl(target).scheme().isEmpty()) {
                                      return target;
                                  }
                                  const auto number = numbers.constFind(resolvePath(page.path, target));
                                  const QString anchor = target.section(u'#', 1);
                                  return number == numbers.cend() ? QString() : QStringLiteral("chapter:%1").arg(*number) + (anchor.isEmpty() ? QString() : u'#' + anchor);
                              },
                              [&](const QString& source) {
                                  const QString path = resolvePath(page.path, source);
                                  return book.images.contains(path) ? path : QString();
                              }};
        const QString html = cleanHtml(page.html, links);
        QString title = titles.value(page.path).simplified();
        title = title.isEmpty() ? firstHeading(html) : title;
        book.chapters.append({title.left(120), html}); // Even empty: the links use the numbers.
    }
    return book;
}

QString mimeOf(const QByteArray& image)
{
    if (image.startsWith("\x89PNG")) {
        return QStringLiteral("image/png");
    }
    if (image.startsWith("GIF8")) {
        return QStringLiteral("image/gif");
    }
    if (image.startsWith("RIFF")) {
        return QStringLiteral("image/webp");
    }
    return image.startsWith("\xFF\xD8") ? QStringLiteral("image/jpeg") : QStringLiteral("image/svg+xml");
}

QByteArray writeEpub(const Book& book)
{
    const QString language = book.language.isEmpty() ? QStringLiteral("en") : book.language;
    const auto page = [&language](const QString& title, const QString& body) {
        return (QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE html>\n<html xmlns=\"http://www.w3.org/1999/xhtml\" "
                               "xmlns:epub=\"http://www.idpf.org/2007/ops\" xml:lang=\"") +
                escape(language) + QStringLiteral("\" lang=\"") + escape(language) + QStringLiteral("\">\n<head><title>") + escape(title) +
                QStringLiteral("</title></head>\n<body>\n") + body + QStringLiteral("\n</body>\n</html>\n"))
            .toUtf8();
    };
    ZipWriter zip;
    zip.add(QStringLiteral("mimetype"), "application/epub+zip", false); // First and without compression, as the standard asks.
    zip.add(QStringLiteral("META-INF/container.xml"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
            "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>\n");
    QString manifest;
    QString spine;
    QString contents;
    QString points;
    QHash<QString, QString> files;
    auto keys = book.images.keys();
    std::ranges::sort(keys);
    for (const auto& key : keys) {
        const QString type = mimeOf(book.images[key]);
        const QString extension = type == QLatin1String("image/svg+xml") ? QStringLiteral("svg") : type.section(u'/', 1);
        const QString file = QStringLiteral("image%1.%2").arg(files.size() + 1).arg(extension);
        files.insert(key, file);
        zip.add(QStringLiteral("OEBPS/") + file, book.images[key], false);
        manifest += QStringLiteral("<item id=\"%1\" href=\"%1\" media-type=\"%2\"%3/>\n").arg(file, type, key == book.cover ? QStringLiteral(" properties=\"cover-image\"") : QString());
    }
    for (qsizetype i = 0; i < book.chapters.size(); ++i) {
        const auto& chapter = book.chapters[i];
        const QString file = QStringLiteral("chapter%1.xhtml").arg(i);
        const QString title = chapter.title.isEmpty() ? QStringLiteral("%1").arg(i + 1) : chapter.title;
        const QString html = cleanHtml(chapter.html, {[](const QString& link) {
                                                          static const QRegularExpression inside(QStringLiteral("^chapter:(\\d+)"));
                                                          return QString(link).replace(inside, QStringLiteral("chapter\\1.xhtml"));
                                                      },
                                                      [&files](const QString& image) { return files.value(image); }});
        zip.add(QStringLiteral("OEBPS/") + file, page(title, html.trimmed().isEmpty() ? QStringLiteral("<p></p>") : html));
        manifest += QStringLiteral("<item id=\"chapter%1\" href=\"%2\" media-type=\"application/xhtml+xml\"/>\n").arg(i).arg(file);
        spine += QStringLiteral("<itemref idref=\"chapter%1\"/>").arg(i);
        contents += QStringLiteral("<li><a href=\"") + file + QStringLiteral("\">") + escape(title) + QStringLiteral("</a></li>\n");
        points += QStringLiteral("<navPoint id=\"point%1\" playOrder=\"%2\"><navLabel><text>").arg(i).arg(i + 1) + escape(title) +
                  QStringLiteral("</text></navLabel><content src=\"") + file + QStringLiteral("\"/></navPoint>\n");
    }
    // The identifier depends on the content: converting twice gives the same book.
    const QByteArray digest = QCryptographicHash::hash((book.title + contents).toUtf8(), QCryptographicHash::Sha256).toHex();
    const QString identifier = QStringLiteral("urn:sha256:") + QString::fromLatin1(digest);
    zip.add(QStringLiteral("OEBPS/nav.xhtml"), page(book.title, QStringLiteral("<nav epub:type=\"toc\" id=\"toc\"><ol>\n") + contents + QStringLiteral("</ol></nav>")));
    zip.add(QStringLiteral("OEBPS/toc.ncx"),
            (QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" version=\"2005-1\"><head><meta name=\"dtb:uid\" content=\"") +
             identifier + QStringLiteral("\"/></head><docTitle><text>") + escape(book.title) + QStringLiteral("</text></docTitle><navMap>\n") + points + QStringLiteral("</navMap></ncx>\n"))
                .toUtf8());
    QString creators;
    for (const auto& author : book.authors) {
        creators += QStringLiteral("<dc:creator>") + escape(author) + QStringLiteral("</dc:creator>");
    }
    const QString coverMeta = files.contains(book.cover) ? QStringLiteral("<meta name=\"cover\" content=\"%1\"/>").arg(files.value(book.cover)) : QString();
    zip.add(QStringLiteral("OEBPS/content.opf"),
            (QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\">\n"
                            "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">") +
             identifier + QStringLiteral("</dc:identifier><dc:title>") + escape(book.title) + QStringLiteral("</dc:title>") + creators + QStringLiteral("<dc:language>") +
             escape(language) + QStringLiteral("</dc:language><meta property=\"dcterms:modified\">2000-01-01T00:00:00Z</meta>") + coverMeta +
             QStringLiteral("</metadata>\n<manifest>\n<item id=\"nav\" href=\"nav.xhtml\" media-type=\"application/xhtml+xml\" properties=\"nav\"/>\n"
                            "<item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>\n") +
             manifest + QStringLiteral("</manifest>\n<spine toc=\"ncx\">") + spine + QStringLiteral("</spine>\n</package>\n"))
                .toUtf8());
    return zip.finish();
}

// --- FictionBook ---

Result<Book> readFb2(const QByteArray& data)
{
    static const QHash<QString, QString> names{{QStringLiteral("p"), QStringLiteral("p")}, {QStringLiteral("emphasis"), QStringLiteral("i")}, {QStringLiteral("strong"), QStringLiteral("b")},
                                               {QStringLiteral("cite"), QStringLiteral("blockquote")}, {QStringLiteral("epigraph"), QStringLiteral("blockquote")},
                                               {QStringLiteral("subtitle"), QStringLiteral("h3")}, {QStringLiteral("v"), QStringLiteral("p")}, {QStringLiteral("text-author"), QStringLiteral("p")},
                                               {QStringLiteral("sub"), QStringLiteral("sub")}, {QStringLiteral("sup"), QStringLiteral("sup")}, {QStringLiteral("code"), QStringLiteral("code")},
                                               {QStringLiteral("strikethrough"), QStringLiteral("s")}, {QStringLiteral("table"), QStringLiteral("table")}, {QStringLiteral("tr"), QStringLiteral("tr")},
                                               {QStringLiteral("td"), QStringLiteral("td")}, {QStringLiteral("th"), QStringLiteral("th")}};
    Book book;
    QString html;
    QStringList author;
    QStringList path;
    bool seen = false;
    const auto href = [](const QXmlStreamAttributes& attributes) {
        const auto it = std::ranges::find_if(attributes, [](const auto& each) { return each.name() == QLatin1String("href"); });
        return it == attributes.end() ? QString() : it->value().toString();
    };
    QXmlStreamReader xml(data);
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        const QString name = xml.name().toString();
        const bool inBody = path.contains(QLatin1String("body"));
        const bool inTitleInfo = path.contains(QLatin1String("title-info"));
        if (token == QXmlStreamReader::StartElement) {
            seen = seen || name == QLatin1String("FictionBook");
            if (name == QLatin1String("binary")) {
                const QString id = xml.attributes().value(QLatin1String("id")).toString();
                book.images.insert(id, QByteArray::fromBase64(xml.readElementText().toLatin1()));
                continue;
            }
            if (inBody && name == QLatin1String("section") && path.last() == QLatin1String("body")) {
                addChapter(book, {}, html);
                html.clear();
            }
            const QString id = xml.attributes().value(QLatin1String("id")).toString();
            if (inBody && !id.isEmpty()) {
                html += QStringLiteral("<a id=\"") + escape(id) + QStringLiteral("\"></a>");
            }
            if (name == QLatin1String("image")) {
                const QString image = href(xml.attributes()).mid(1);
                if (path.contains(QLatin1String("coverpage"))) {
                    book.cover = image;
                } else if (inBody) {
                    html += QStringLiteral("<img src=\"") + escape(image) + QStringLiteral("\"/>");
                }
            } else if (inBody && name == QLatin1String("title")) {
                html += path.count(QStringLiteral("section")) > 1 ? QStringLiteral("<h3>") : QStringLiteral("<h2>");
            } else if (inBody && name == QLatin1String("empty-line")) {
                html += QStringLiteral("<br/>");
            } else if (inBody && name == QLatin1String("a")) {
                html += QStringLiteral("<a href=\"") + escape(href(xml.attributes())) + QStringLiteral("\">");
            } else if (inBody && names.contains(name) && !path.contains(QLatin1String("title"))) {
                html += u'<' + names[name] + u'>';
            }
            path.append(name);
        } else if (token == QXmlStreamReader::EndElement && !path.isEmpty()) {
            path.removeLast();
            if (inTitleInfo && name == QLatin1String("author")) {
                book.authors.append(author.join(u' '));
                author.clear();
            } else if (inBody && name == QLatin1String("title")) {
                html += path.count(QStringLiteral("section")) > 1 ? QStringLiteral("</h3>") : QStringLiteral("</h2>");
            } else if (inBody && name == QLatin1String("a")) {
                html += QStringLiteral("</a>");
            } else if (inBody && names.contains(name)) {
                html += path.contains(QLatin1String("title")) ? QStringLiteral(" ") : QStringLiteral("</") + names[name] + u'>';
            } else if (name == QLatin1String("body")) {
                addChapter(book, {}, html);
                html.clear();
            }
        } else if (token == QXmlStreamReader::Characters) {
            const QString text = xml.text().toString();
            if (inBody) {
                html += escape(text);
            } else if (inTitleInfo && !text.trimmed().isEmpty()) {
                if (path.contains(QLatin1String("author"))) {
                    if (path.last().endsWith(QLatin1String("-name"))) {
                        author.append(text.simplified());
                    }
                } else if (path.last() == QLatin1String("book-title")) {
                    book.title += text.simplified();
                } else if (path.last() == QLatin1String("lang")) {
                    book.language = text.simplified();
                }
            }
        }
    }
    if (!seen || (xml.hasError() && book.chapters.isEmpty())) {
        return fail(ErrorCode::Format, QStringLiteral("This file is not a FictionBook"));
    }
    for (auto& chapter : book.chapters) { // The images are at the end of the file.
        chapter.html = cleanHtml(chapter.html, {nullptr, [&book](const QString& image) { return book.images.contains(image) ? image : QString(); }});
    }
    resolveAnchors(book);
    return book;
}

// --- Other formats ---

Book readText(const QByteArray& data)
{
    QString text = decodeBytes(data);
    text.remove(QChar::ByteOrderMark).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    static const QRegularExpression blank(QStringLiteral("\n[ \t]*\n\\s*"));
    static const QRegularExpression heading(QStringLiteral("^(chapter|chapitre|kapitel|cap[ií]tulo|capitolo|part|partie|livre|book)\\b.{0,80}$"), QRegularExpression::CaseInsensitiveOption);
    Book book;
    QString html;
    QString title;
    for (const auto& block : text.split(blank, Qt::SkipEmptyParts)) {
        const QString line = block.simplified();
        if (heading.match(line).hasMatch()) {
            addChapter(book, title, html);
            title = line;
            html = QStringLiteral("<h2>") + escape(line) + QStringLiteral("</h2>\n");
        } else {
            html += QStringLiteral("<p>") + escape(block.trimmed()) + QStringLiteral("</p>\n");
        }
    }
    addChapter(book, title, html);
    return book;
}

Book readHtml(const QByteArray& data)
{
    const QString text = decodeBytes(data);
    static const QRegularExpression title(QStringLiteral("<title[^>]*>(.*?)</title>"), QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
    Book book;
    book.title = bookText(title.match(text).captured(1)).simplified();
    addChapter(book, {}, cleanHtml(text, {nullptr, [](const QString&) { return QString(); }}));
    resolveAnchors(book);
    return book;
}

Result<Book> readComic(const QByteArray& data)
{
    const auto zip = ZipReader::open(data);
    if (!zip) {
        return std::unexpected(zip.error());
    }
    static const QStringList extensions{QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"), QStringLiteral("gif"), QStringLiteral("webp")};
    QStringList names;
    std::ranges::copy_if(zip->names(), std::back_inserter(names), [](const QString& name) {
        return extensions.contains(QFileInfo(name).suffix().toLower()) && !name.startsWith(QLatin1String("__MACOSX"));
    });
    QCollator natural(QLocale::c());
    natural.setNumericMode(true); // Page 10 is after page 9.
    std::ranges::sort(names, [&natural](const QString& a, const QString& b) { return natural.compare(a, b) < 0; });
    Book book;
    for (const auto& name : names) {
        if (auto image = zip->read(name)) {
            book.cover = book.cover.isEmpty() ? name : book.cover;
            book.images.insert(name, std::move(*image));
            addChapter(book, QString::number(book.chapters.size() + 1), QStringLiteral("<p><img src=\"") + escape(name) + QStringLiteral("\"/></p>"));
        }
    }
    return book;
}

QByteArray writeHtml(const Book& book)
{
    QString text = QStringLiteral("<!DOCTYPE html>\n<html lang=\"%1\">\n<head><meta charset=\"utf-8\"><title>").arg(escape(book.language)) + escape(book.title) +
                   QStringLiteral("</title>\n<style>body{max-width:42em;margin:2em auto;padding:0 1em;font:1.1em/1.6 serif}img{max-width:100%}</style></head>\n<body>\n<h1>") +
                   escape(book.title) + QStringLiteral("</h1>\n");
    for (qsizetype i = 0; i < book.chapters.size(); ++i) {
        const HtmlLinks links{[](const QString& link) {
                                  if (!link.startsWith(QLatin1String("chapter:"))) {
                                      return link;
                                  }
                                  const QString anchor = link.section(u'#', 1);
                                  return u'#' + (anchor.isEmpty() ? QStringLiteral("chapter") + link.mid(8) : anchor);
                              },
                              [&book](const QString& image) {
                                  const QByteArray content = book.images.value(image);
                                  return content.isEmpty() ? QString() : QStringLiteral("data:") + mimeOf(content) + QStringLiteral(";base64,") + QString::fromLatin1(content.toBase64());
                              }};
        text += QStringLiteral("<section id=\"chapter%1\">\n").arg(i) + cleanHtml(book.chapters[i].html, links) + QStringLiteral("\n</section>\n");
    }
    return (text + QStringLiteral("</body>\n</html>\n")).toUtf8();
}

QByteArray writeText(const Book& book)
{
    QString text = book.title + u'\n' + book.authors.join(QLatin1String(", ")) + QStringLiteral("\n\n");
    for (const auto& chapter : book.chapters) {
        text += bookText(chapter.html).trimmed() + QStringLiteral("\n\n\n");
    }
    return text.toUtf8();
}

} // namespace

QString cleanHtml(const QString& html, const HtmlLinks& links)
{
    static const QSet<QString> kept{
        QStringLiteral("p"), QStringLiteral("div"), QStringLiteral("span"), QStringLiteral("h1"), QStringLiteral("h2"), QStringLiteral("h3"), QStringLiteral("h4"), QStringLiteral("h5"),
        QStringLiteral("h6"), QStringLiteral("b"), QStringLiteral("strong"), QStringLiteral("i"), QStringLiteral("em"), QStringLiteral("u"), QStringLiteral("s"), QStringLiteral("small"),
        QStringLiteral("sub"), QStringLiteral("sup"), QStringLiteral("a"), QStringLiteral("ul"), QStringLiteral("ol"), QStringLiteral("li"), QStringLiteral("dl"), QStringLiteral("dt"),
        QStringLiteral("dd"), QStringLiteral("blockquote"), QStringLiteral("pre"), QStringLiteral("code"), QStringLiteral("cite"), QStringLiteral("table"), QStringLiteral("tr"),
        QStringLiteral("td"), QStringLiteral("th")};
    static const QHash<QString, QString> renamed{{QStringLiteral("section"), QStringLiteral("div")}, {QStringLiteral("article"), QStringLiteral("div")}, {QStringLiteral("figure"), QStringLiteral("div")},
                                                 {QStringLiteral("figcaption"), QStringLiteral("p")}, {QStringLiteral("center"), QStringLiteral("div")}, {QStringLiteral("strike"), QStringLiteral("s")},
                                                 {QStringLiteral("del"), QStringLiteral("s")}, {QStringLiteral("tt"), QStringLiteral("code")}, {QStringLiteral("aside"), QStringLiteral("div")}};
    static const QSet<QString> dropped{QStringLiteral("script"), QStringLiteral("style"), QStringLiteral("head"), QStringLiteral("title"), QStringLiteral("iframe"), QStringLiteral("object"),
                                       QStringLiteral("noscript"), QStringLiteral("template"), QStringLiteral("form"), QStringLiteral("audio"), QStringLiteral("video")};
    static const QSet<QString> blocks{QStringLiteral("p"), QStringLiteral("div"), QStringLiteral("h1"), QStringLiteral("h2"), QStringLiteral("h3"), QStringLiteral("h4"), QStringLiteral("h5"), QStringLiteral("h6"),
                                      QStringLiteral("ul"), QStringLiteral("ol"), QStringLiteral("dl"), QStringLiteral("blockquote"), QStringLiteral("pre"), QStringLiteral("table"), QStringLiteral("hr")};
    static const QRegularExpression tagPattern(QStringLiteral("<!--.*?-->|<!\\[CDATA\\[.*?\\]\\]>|<[!?][^>]*>|<(/?)([a-zA-Z][\\w:.-]*)((?:[^>\"']|\"[^\"]*\"|'[^']*')*)>"),
                                               QRegularExpression::DotMatchesEverythingOption);
    QString out;
    out.reserve(html.size());
    QStringList open;
    QSet<QString> identifiers;
    QString skipping; // Element whose content is removed.
    qsizetype last = 0;
    const auto closeUntil = [&](qsizetype depth) {
        while (open.size() > depth) {
            out += QStringLiteral("</") + open.takeLast() + u'>';
        }
    };
    const auto text = [&](QStringView part) {
        if (skipping.isEmpty() && !part.isEmpty()) {
            out += escape(decodeText(part.toString()));
        }
    };
    for (auto it = tagPattern.globalMatch(html); it.hasNext();) {
        const auto match = it.next();
        text(QStringView(html).mid(last, match.capturedStart() - last));
        last = match.capturedEnd();
        QString name = match.captured(2).toLower();
        const bool closing = !match.captured(1).isEmpty();
        const QString attributes = match.captured(3);
        const bool alone = attributes.endsWith(u'/');
        if (!skipping.isEmpty()) {
            if (closing && name == skipping) {
                skipping.clear();
            }
            continue;
        }
        if (dropped.contains(name)) {
            skipping = closing || alone ? QString() : name;
            continue;
        }
        name = renamed.value(name, name);
        if (closing) {
            if (const auto depth = open.lastIndexOf(name); depth >= 0) {
                closeUntil(depth);
            }
            continue;
        }
        QString id = attributeOf(attributes, QStringLiteral("id"));
        id = id.isEmpty() && name == QLatin1String("a") ? attributeOf(attributes, QStringLiteral("name")) : id;
        static const QRegularExpression notAllowed(QStringLiteral("[^\\w.:-]"));
        id.remove(notAllowed);
        if (id.isEmpty() || identifiers.contains(id)) {
            id.clear();
        } else {
            identifiers.insert(id);
            id = QStringLiteral(" id=\"") + id + u'"';
        }
        if (name == QLatin1String("br") || name == QLatin1String("hr")) {
            if (name == QLatin1String("hr") && open.contains(QLatin1String("p"))) {
                closeUntil(open.indexOf(QLatin1String("p")));
            }
            out += u'<' + name + QStringLiteral("/>");
            continue;
        }
        if (name == QLatin1String("img") || name == QLatin1String("image")) { // The second one is in SVG covers.
            QString source;
            for (const char* key : {"src", "xlink:href", "href", "recindex"}) {
                source = source.isEmpty() ? attributeOf(attributes, QLatin1String(key)) : source;
            }
            static const QRegularExpression outside(QStringLiteral("^\\s*(/|\\\\|[A-Za-z][A-Za-z0-9+.-]*:)"));
            // Without a rule, only a name of the book itself is kept: never a site or a file of the disk.
            source = links.image ? links.image(source) : outside.match(source).hasMatch() ? QString() : source;
            if (!source.isEmpty()) {
                out += QStringLiteral("<img src=\"") + escape(source) + QStringLiteral("\" alt=\"") + escape(attributeOf(attributes, QStringLiteral("alt"))) + QStringLiteral("\"/>");
            }
            continue;
        }
        if (!kept.contains(name)) {
            continue; // The text inside stays.
        }
        // A block, or another cell, ends what cannot contain it.
        if (blocks.contains(name) && open.contains(QLatin1String("p"))) {
            closeUntil(open.indexOf(QLatin1String("p")));
        } else if ((name == QLatin1String("li") || name == QLatin1String("td") || name == QLatin1String("th") || name == QLatin1String("tr") || name == QLatin1String("dd") ||
                    name == QLatin1String("dt")) &&
                   !open.isEmpty() && (open.last() == name || (name == QLatin1String("tr") && open.last() == QLatin1String("td")))) {
            closeUntil(open.lastIndexOf(name) >= 0 ? open.lastIndexOf(name) : open.size() - 1);
        }
        QString extra = id;
        if (name == QLatin1String("a")) {
            if (const auto depth = open.lastIndexOf(name); depth >= 0) {
                closeUntil(depth);
            }
            QString link = attributeOf(attributes, QStringLiteral("href"));
            link = links.link && !link.isEmpty() ? links.link(link) : link;
            const QString scheme = QUrl(link).scheme().toLower();
            const bool allowed = scheme.isEmpty() || scheme == QLatin1String("http") || scheme == QLatin1String("https") || scheme == QLatin1String("mailto") || scheme == QLatin1String("chapter");
            if (!link.isEmpty() && allowed) {
                extra += QStringLiteral(" href=\"") + escape(link) + u'"';
            }
        }
        for (const char* key : {"colspan", "rowspan"}) {
            if (const int value = attributeOf(attributes, QLatin1String(key)).toInt(); value > 1 && value < 100) {
                extra += QStringLiteral(" %1=\"%2\"").arg(QLatin1String(key)).arg(value);
            }
        }
        if (open.size() >= kMaxDepth) {
            continue;
        }
        out += u'<' + name + extra + u'>';
        open.append(name);
        if (alone) {
            closeUntil(open.size() - 1);
        }
    }
    text(QStringView(html).mid(last));
    closeUntil(0);
    return out;
}

QString bookText(const QString& html)
{
    static const QRegularExpression ends(QStringLiteral("</(p|div|h[1-6]|li|tr|blockquote|pre|dt|dd)>|<[bh]r\\s*/?>"));
    static const QRegularExpression tag(QStringLiteral("<[^>]*>"));
    static const QRegularExpression lines(QStringLiteral("[ \t]*\n[ \t]*(\n[ \t]*)+"));
    QString text = html;
    text.replace(ends, QStringLiteral("\n")).remove(tag).replace(lines, QStringLiteral("\n\n"));
    return decodeText(text);
}

void resolveAnchors(Book& book)
{
    static const QRegularExpression identifier(QStringLiteral(" id=\"([^\"]+)\""));
    QHash<QString, qsizetype> chapters;
    for (qsizetype i = 0; i < book.chapters.size(); ++i) {
        for (auto it = identifier.globalMatch(book.chapters[i].html); it.hasNext();) {
            const QString id = it.next().captured(1);
            if (!chapters.contains(id)) {
                chapters.insert(id, i);
            }
        }
    }
    for (auto& chapter : book.chapters) {
        chapter.html = cleanHtml(chapter.html, {[&chapters](const QString& link) {
                                                    if (!link.startsWith(u'#')) {
                                                        return link;
                                                    }
                                                    const auto it = chapters.constFind(link.mid(1));
                                                    return it == chapters.cend() ? QString() : QStringLiteral("chapter:%1").arg(*it) + link;
                                                },
                                                nullptr});
    }
}

const QStringList& readableBooks()
{
    static const QStringList formats{QStringLiteral("epub"), QStringLiteral("mobi"), QStringLiteral("azw3"), QStringLiteral("azw"), QStringLiteral("prc"), QStringLiteral("fb2"),
                                     QStringLiteral("fb2.zip"), QStringLiteral("cbz"), QStringLiteral("html"), QStringLiteral("htm"), QStringLiteral("txt")};
    return formats;
}

const QStringList& writableBooks()
{
    static const QStringList formats{QStringLiteral("epub"), QStringLiteral("mobi"), QStringLiteral("html"), QStringLiteral("txt")};
    return formats;
}

QString bookFormat(const QString& path)
{
    const QString name = path.toLower();
    if (name.endsWith(QLatin1String(".fb2.zip"))) {
        return QStringLiteral("fb2.zip");
    }
    const QString suffix = QFileInfo(name).suffix();
    return suffix == QLatin1String("pdf") || readableBooks().contains(suffix) ? suffix : QString();
}

Result<Book> readBook(const QByteArray& data, const QString& format, const QString& name)
{
    Result<Book> book = fail(ErrorCode::InvalidArgument, QStringLiteral("This format cannot be read: %1").arg(format));
    if (format == QLatin1String("epub")) {
        book = readEpub(data);
    } else if (format == QLatin1String("mobi") || format == QLatin1String("azw3") || format == QLatin1String("azw") || format == QLatin1String("prc")) {
        book = readMobi(data);
    } else if (format == QLatin1String("fb2")) {
        book = readFb2(data);
    } else if (format == QLatin1String("fb2.zip")) {
        const auto zip = ZipReader::open(data);
        const auto content = zip && !zip->names().isEmpty() ? zip->read(zip->names().first()) : Result<QByteArray>(fail(ErrorCode::Format, QStringLiteral("This archive is empty")));
        book = content ? readFb2(*content) : Result<Book>(std::unexpected(content.error()));
    } else if (format == QLatin1String("cbz")) {
        book = readComic(data);
    } else if (format == QLatin1String("html") || format == QLatin1String("htm")) {
        book = readHtml(data);
    } else if (format == QLatin1String("txt")) {
        book = readText(data);
    }
    if (!book) {
        return book;
    }
    if (std::ranges::none_of(book->chapters, [](const Chapter& chapter) { return !chapter.html.trimmed().isEmpty(); })) {
        return fail(ErrorCode::Format, QStringLiteral("This book is empty"));
    }
    book->title = book->title.isEmpty() ? name : book->title;
    book->authors.removeAll(QString());
    return book;
}

Result<QByteArray> writeBook(const Book& book, const QString& format)
{
    if (format == QLatin1String("epub")) {
        return writeEpub(book);
    }
    if (format == QLatin1String("mobi")) {
        return writeMobi(book);
    }
    if (format == QLatin1String("html")) {
        return writeHtml(book);
    }
    if (format == QLatin1String("txt")) {
        return writeText(book);
    }
    return fail(ErrorCode::InvalidArgument, QStringLiteral("This format cannot be written: %1").arg(format));
}

} // namespace mse
