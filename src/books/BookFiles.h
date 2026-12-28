/// @file BookFiles.h
/// Files of electronic books, with PDF. It needs the graphical libraries of Qt.
#pragma once

#include "core/Ebook.h"

namespace mse {

/// The program was compiled with Qt PDF, so it can read this format.
[[nodiscard]] bool canReadPdf();
/// Formats offered for a conversion: those of writableBooks(), and PDF.
[[nodiscard]] QStringList targetFormats();

/// The text of a PDF is read page by page: its layout and its images are lost.
[[nodiscard]] Result<Book> loadBook(const QString& path);
[[nodiscard]] Status saveBook(const Book& book, const QString& path);

/// Converts a file. Never replaces an existing one. The format is the extension of the target.
[[nodiscard]] Status convertBook(const QString& source, const QString& target);

} // namespace mse
