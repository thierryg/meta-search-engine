/// @file Ebook.h
/// Electronic books: one model in memory, with readers and writers for each format.
#pragma once

#include "core/Result.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QStringList>

#include <functional>

namespace mse {

struct Chapter
{
    QString title;
    QString html; ///< Content of the body, already cleaned by cleanHtml().
};

/// A link to another place of the book is "chapter:N" or "chapter:N#id". An image is a key of `images`.
struct Book
{
    QString title;
    QStringList authors;
    QString language;
    QString cover; ///< Key of `images`, or empty.
    QList<Chapter> chapters;
    QHash<QString, QByteArray> images;
};

/// Changes of the links while a text is cleaned. An empty answer removes the link or the image.
struct HtmlLinks
{
    std::function<QString(const QString&)> link;
    std::function<QString(const QString&)> image;
};

/// Keeps the structure of a text and removes everything else: scripts, styles, forms, remote
/// images, unknown elements. The output is well-formed XHTML, even when the input is not.
[[nodiscard]] QString cleanHtml(const QString& html, const HtmlLinks& links = {});
[[nodiscard]] QString bookText(const QString& html);

/// Extensions that this program can read or write, in lower case. PDF is handled apart, because
/// it needs the graphical libraries (see PdfBook.h).
[[nodiscard]] const QStringList& readableBooks();
[[nodiscard]] const QStringList& writableBooks();
/// Extension of a book, such as "epub" or "fb2.zip". Empty when it is not one.
[[nodiscard]] QString bookFormat(const QString& path);

/// A protected book (DRM) is refused: the protection is never removed.
[[nodiscard]] Result<Book> readBook(const QByteArray& data, const QString& format, const QString& name = {});
[[nodiscard]] Result<QByteArray> writeBook(const Book& book, const QString& format);

// Parts of the readers and writers above.
[[nodiscard]] Result<Book> readMobi(const QByteArray& data);
[[nodiscard]] QByteArray writeMobi(const Book& book);
/// Replaces the links "#id" with the chapter that contains the identifier.
void resolveAnchors(Book& book);

} // namespace mse
