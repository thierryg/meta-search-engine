#include "books/BookFiles.h"

#include "core/Files.h"

#include <QBuffer>
#include <QFileInfo>
#include <QImage>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QTextDocument>

#ifdef MSE_WITH_PDF
#include <QPdfDocument>
#include <QPdfSelection>
#endif

namespace mse {
namespace {

constexpr qint64 kMaxFile = 512 * 1024 * 1024;
constexpr int kPagesInChapter = 20;

#ifdef MSE_WITH_PDF

/// Joins the lines of a page into paragraphs.
QString paragraphs(const QString& text)
{
    QString html;
    QString paragraph;
    const auto lines = text.split(QRegularExpression(QStringLiteral("\r?\n")));
    qsizetype longest = 0;
    for (const auto& line : lines) {
        longest = std::max(longest, line.size());
    }
    const auto flush = [&] {
        if (!paragraph.isEmpty()) {
            html += QStringLiteral("<p>") + paragraph.toHtmlEscaped() + QStringLiteral("</p>\n");
            paragraph.clear();
        }
    };
    for (const auto& raw : lines) {
        const QString line = raw.simplified();
        if (line.isEmpty()) {
            flush();
            continue;
        }
        if (paragraph.endsWith(QChar(0x00AD)) || (paragraph.endsWith(u'-') && line.front().isLower())) {
            paragraph.chop(1); // A word cut at the end of the line.
        } else if (!paragraph.isEmpty()) {
            paragraph += u' ';
        }
        paragraph += line;
        static const QString ends = QStringLiteral(".!?:;»”\"");
        if (ends.contains(line.back()) && raw.size() < longest * 8 / 10) {
            flush();
        }
    }
    flush();
    return html;
}

Result<Book> readPdf(const QString& path)
{
    QPdfDocument document;
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
    constexpr auto kNone = QPdfDocument::Error::None;
    constexpr auto kPassword = QPdfDocument::Error::IncorrectPassword;
    constexpr auto kSecurity = QPdfDocument::Error::UnsupportedSecurityScheme;
    constexpr auto kTitle = QPdfDocument::MetaDataField::Title;
    constexpr auto kAuthor = QPdfDocument::MetaDataField::Author;
#else
    constexpr auto kNone = QPdfDocument::NoError;
    constexpr auto kPassword = QPdfDocument::IncorrectPasswordError;
    constexpr auto kSecurity = QPdfDocument::UnsupportedSecuritySchemeError;
    constexpr auto kTitle = QPdfDocument::Title;
    constexpr auto kAuthor = QPdfDocument::Author;
#endif
    if (const auto error = document.load(path); error != kNone) {
        return error == kPassword || error == kSecurity
                   ? fail(ErrorCode::Blocked, QStringLiteral("This PDF is protected. The protection is never removed"))
                   : fail(ErrorCode::Format, QStringLiteral("This file is not a readable PDF"));
    }
    Book book;
    book.title = document.metaData(kTitle).toString().simplified();
    if (const QString author = document.metaData(kAuthor).toString().simplified(); !author.isEmpty()) {
        book.authors = {author};
    }
    for (int page = 0; page < document.pageCount(); page += kPagesInChapter) {
        QString html;
        const int last = std::min(page + kPagesInChapter, document.pageCount());
        for (int i = page; i < last; ++i) {
            html += paragraphs(document.getAllText(i).text());
        }
        if (!html.isEmpty()) {
            book.chapters.append({QStringLiteral("%1 – %2").arg(page + 1).arg(last), html});
        }
    }
    if (book.chapters.isEmpty()) {
        return fail(ErrorCode::Format, QStringLiteral("This PDF only contains images: its text cannot be extracted"));
    }
    return book;
}

#endif

Status writePdf(const Book& book, const QString& path)
{
    QByteArray content;
    QBuffer buffer(&content);
    buffer.open(QIODevice::WriteOnly);
    {
        QPdfWriter writer(&buffer);
        writer.setTitle(book.title);
        writer.setCreator(QStringLiteral("Meta Search Engine"));
        writer.setPageSize(QPageSize(QPageSize::A5));
        writer.setResolution(300);
        QTextDocument document;
        QFont font(QStringLiteral("serif"));
        font.setPointSizeF(10.5);
        document.setDefaultFont(font);
        const int width = 1500; // Of the page in points of 300 dpi, without the margins.
        for (auto it = book.images.cbegin(); it != book.images.cend(); ++it) {
            QImage image = QImage::fromData(*it);
            if (!image.isNull()) {
                image = image.width() > width / 4 ? image.scaledToWidth(width / 4, Qt::SmoothTransformation) : image;
                document.addResource(QTextDocument::ImageResource, QUrl(it.key()), image);
            }
        }
        QString html = QStringLiteral("<h1>") + book.title.toHtmlEscaped() + QStringLiteral("</h1><p>") + book.authors.join(QLatin1String(", ")).toHtmlEscaped() + QStringLiteral("</p>");
        for (const auto& chapter : book.chapters) {
            html += QStringLiteral("<div style=\"page-break-before:always\"></div>") + cleanHtml(chapter.html, {[](const QString& link) {
                                                                                                                    return link.startsWith(QLatin1String("chapter:")) ? QString() : link;
                                                                                                                },
                                                                                                                [&book](const QString& image) { return book.images.contains(image) ? image : QString(); }});
        }
        document.setHtml(html);
        document.print(&writer);
    }
    return content.isEmpty() ? Status(fail(ErrorCode::Io, QStringLiteral("The PDF could not be written"))) : writeFile(path, content);
}

} // namespace

bool canReadPdf()
{
#ifdef MSE_WITH_PDF
    return true;
#else
    return false;
#endif
}

QStringList targetFormats()
{
    return writableBooks() + QStringList{QStringLiteral("pdf")};
}

Result<Book> loadBook(const QString& path)
{
    const QString format = bookFormat(path);
    const QString name = QFileInfo(path).completeBaseName();
    if (format == QLatin1String("pdf")) {
#ifdef MSE_WITH_PDF
        auto book = readPdf(path);
        if (book && book->title.isEmpty()) {
            book->title = name;
        }
        return book;
#else
        return fail(ErrorCode::Unavailable, QStringLiteral("This program was compiled without the reader of PDF files"));
#endif
    }
    const auto data = readFile(path, kMaxFile);
    return data ? readBook(*data, format, name) : Result<Book>(std::unexpected(data.error()));
}

Status saveBook(const Book& book, const QString& path)
{
    const QString format = QFileInfo(path).suffix().toLower();
    if (QFileInfo::exists(path)) {
        return fail(ErrorCode::Io, QStringLiteral("%1 already exists").arg(path));
    }
    if (format == QLatin1String("pdf")) {
        return writePdf(book, path);
    }
    const auto content = writeBook(book, format);
    return content ? writeFile(path, *content) : Status(std::unexpected(content.error()));
}

Status convertBook(const QString& source, const QString& target)
{
    const auto book = loadBook(source);
    return book ? saveBook(*book, target) : Status(std::unexpected(book.error()));
}

} // namespace mse
