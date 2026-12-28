/// @file BookWindow.h
/// Reads the electronic books inside the program.
#pragma once

#include "books/BookFiles.h"

#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QTextBrowser>
#include <QWidget>

class QPdfDocument;
class QPdfView;

namespace mse {

/// Shows one chapter. It only loads the images of the book: nothing comes from the disk or from
/// the network, and nothing is executed.
class BookView final : public QTextBrowser
{
    Q_OBJECT

public:
    explicit BookView(QWidget* parent = nullptr);

    void setBook(const Book* book) { m_book = book; }

signals:
    void linkRequested(const QString& link);

protected:
    [[nodiscard]] QVariant loadResource(int type, const QUrl& name) override;

private:
    const Book* m_book{nullptr};
};

/// Window with the contents, the text or the pages, a search and the conversion.
class BookWindow final : public QWidget
{
    Q_OBJECT

public:
    /// Opens a file in its own window. PDF opens in the viewer of the desktop when this program was
    /// compiled without Qt PDF.
    static void open(QWidget* parent, const QString& path);

    explicit BookWindow(const QString& path, QWidget* parent = nullptr);
    ~BookWindow() override;

    [[nodiscard]] int count() const;
    [[nodiscard]] int current() const { return m_current; }
    /// Shows a chapter, or a page of a PDF.
    void go(int number, const QString& anchor = {});
    /// Finds the next place. Returns false when the book does not contain the text.
    bool find(const QString& text);
    void zoom(int steps);

signals:
    void loaded();

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void load();
    void show(Book book);
    void showPdf();
    void updateActions();
    void follow(const QString& link);

    QString m_path;
    Book m_book;
    int m_current{-1};
    QListWidget* m_contents;
    QStackedWidget* m_stack;
    BookView* m_view;
    QLabel* m_state;
    QLabel* m_position;
    QLineEdit* m_search;
    QPushButton *m_previous, *m_next, *m_convert;
    QPdfDocument* m_pdf{nullptr};
    QPdfView* m_pages{nullptr};
};

/// Asks for a format, then converts the files next to the originals.
void offerConversion(QWidget* parent, const QStringList& paths);
/// First free name: "book.epub", then "book (2).epub".
[[nodiscard]] QString freeName(const QString& source, const QString& format);

} // namespace mse
