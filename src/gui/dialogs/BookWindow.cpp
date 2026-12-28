#include "gui/dialogs/BookWindow.h"

#include "gui/Async.h"
#include "gui/Texts.h"
#include "gui/Theme.h"
#include "gui/widgets/Widgets.h"

#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QMessageBox>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>

#ifdef MSE_WITH_PDF
#include <QPdfBookmarkModel>
#include <QPdfDocument>
#include <QPdfSelection>
#include <QPdfView>
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
#include <QPdfPageNavigator>
#else
#include <QPdfPageNavigation>
#endif
#endif

namespace mse {
namespace {

/// Place of the last page that was read. The path itself is not written.
QString positionKey(const QString& path)
{
    return QStringLiteral("reading/") + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
}

#ifdef MSE_WITH_PDF

auto* navigation(const QPdfView* view)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
    return view->pageNavigator();
#else
    return view->pageNavigation();
#endif
}

void jump(const QPdfView* view, int page)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
    navigation(view)->jump(page, {});
#else
    navigation(view)->setCurrentPage(page);
#endif
}

#endif

} // namespace

BookView::BookView(QWidget* parent) : QTextBrowser(parent)
{
    setObjectName(QStringLiteral("book"));
    setOpenLinks(false);
    document()->setDocumentMargin(28);
    connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) { emit linkRequested(url.toString()); });
}

QVariant BookView::loadResource(int type, const QUrl& name)
{
    if (type != QTextDocument::ImageResource || !m_book) {
        return {};
    }
    QImage image = QImage::fromData(m_book->images.value(name.toString()));
    const int width = std::max(120, viewport()->width() - 80);
    return image.width() > width ? image.scaledToWidth(width, Qt::SmoothTransformation) : image;
}

void BookWindow::open(QWidget* parent, const QString& path)
{
    if (bookFormat(path) == QLatin1String("pdf") && !canReadPdf()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        return;
    }
    auto* window = new BookWindow(path, parent);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->QWidget::show();
}

BookWindow::BookWindow(const QString& path, QWidget* parent) : QWidget(parent, Qt::Window), m_path(path)
{
    setObjectName(QStringLiteral("page"));
    setWindowTitle(QFileInfo(path).fileName());
    resize(980, 760);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 12, 14, 12);
    auto* bar = new QHBoxLayout;
    m_previous = iconButton(QStringLiteral("back"), tr("Previous"), this, [this] { go(m_current - 1); });
    m_next = iconButton(QStringLiteral("forward"), tr("Next"), this, [this] { go(m_current + 1); });
    m_next->setObjectName(QStringLiteral("nextButton"));
    m_position = mutedLabel();
    m_position->setWordWrap(false);
    auto* smaller = new QPushButton(QStringLiteral("A−"));
    smaller->setToolTip(tr("Smaller text"));
    connect(smaller, &QPushButton::clicked, this, [this] { zoom(-1); });
    auto* larger = new QPushButton(QStringLiteral("A+"));
    larger->setToolTip(tr("Larger text"));
    connect(larger, &QPushButton::clicked, this, [this] { zoom(1); });
    m_search = new QLineEdit;
    m_search->setPlaceholderText(tr("Search in the book"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        if (!m_search->text().isEmpty() && !find(m_search->text())) {
            m_position->setText(tr("Not found"));
        }
    });
    m_convert = iconButton(QStringLiteral("convert"), tr("Convert…"), this, [this] { offerConversion(this, {m_path}); });
    for (QWidget* widget : std::initializer_list<QWidget*>{m_previous, m_next, m_position, smaller, larger}) {
        bar->addWidget(widget);
    }
    bar->addWidget(m_search, 1);
    bar->addWidget(m_convert);
    layout->addLayout(bar);

    auto* splitter = new QSplitter;
    m_contents = new QListWidget;
    m_contents->setObjectName(QStringLiteral("contents"));
    connect(m_contents, &QListWidget::itemClicked, this, [this](const QListWidgetItem* item) { go(item->data(Qt::UserRole).toInt()); });
    m_stack = new QStackedWidget;
    m_state = mutedLabel(tr("Opening…"));
    m_state->setAlignment(Qt::AlignCenter);
    m_view = new BookView;
    m_view->setBook(&m_book);
    connect(m_view, &BookView::linkRequested, this, &BookWindow::follow);
    m_stack->addWidget(m_state);
    m_stack->addWidget(m_view);
    splitter->addWidget(m_contents);
    splitter->addWidget(m_stack);
    splitter->setSizes({230, 750});
    splitter->setStretchFactor(1, 1);
    layout->addWidget(splitter, 1);

    const auto shortcut = [this](const QKeySequence& keys, auto action) { connect(new QShortcut(keys, this), &QShortcut::activated, this, action); };
    shortcut(QKeySequence::Find, [this] { m_search->setFocus(); });
    shortcut(QKeySequence::ZoomIn, [this] { zoom(1); });
    shortcut(QKeySequence::ZoomOut, [this] { zoom(-1); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Right), [this] { go(m_current + 1); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Left), [this] { go(m_current - 1); });
    shortcut(QKeySequence::Close, [this] { close(); });
    updateActions();
    load();
}

BookWindow::~BookWindow() = default;

void BookWindow::load()
{
    if (bookFormat(m_path) == QLatin1String("pdf")) {
        QMetaObject::invokeMethod(this, [this] { showPdf(); }, Qt::QueuedConnection);
        return;
    }
    runAsync(this, [path = m_path] { return loadBook(path); }, [this](Result<Book> book) {
        if (book) {
            show(std::move(*book));
        } else {
            m_state->setText(Texts::error(book.error()));
        }
        emit loaded();
    });
}

void BookWindow::show(Book book)
{
    m_book = std::move(book);
    setWindowTitle(m_book.authors.isEmpty() ? m_book.title : QStringLiteral("%1 — %2").arg(m_book.title, m_book.authors.join(QLatin1String(", "))));
    for (int i = 0; i < m_book.chapters.size(); ++i) {
        const auto& chapter = m_book.chapters[i];
        if (!chapter.html.trimmed().isEmpty()) {
            auto* item = new QListWidgetItem(chapter.title.isEmpty() ? QString::number(i + 1) : chapter.title, m_contents);
            item->setData(Qt::UserRole, i);
        }
    }
    m_stack->setCurrentWidget(m_view);
    go(QSettings().value(positionKey(m_path), 0).toInt());
}

void BookWindow::showPdf()
{
#ifdef MSE_WITH_PDF
    m_pdf = new QPdfDocument(this);
    m_pdf->load(m_path);
    if (m_pdf->status() != QPdfDocument::Status::Ready) {
        m_state->setText(tr("This PDF is protected or damaged."));
        emit loaded();
        return;
    }
    if (const QString title = m_pdf->metaData(QPdfDocument::MetaDataField::Title).toString().simplified(); !title.isEmpty()) {
        setWindowTitle(title);
    }
    m_pages = new QPdfView(this);
    m_pages->setDocument(m_pdf);
    m_pages->setPageMode(QPdfView::PageMode::MultiPage);
    m_pages->setZoomMode(QPdfView::ZoomMode::FitToWidth);
    m_stack->addWidget(m_pages);
    m_stack->setCurrentWidget(m_pages);
    auto* bookmarks = new QPdfBookmarkModel(this);
    bookmarks->setDocument(m_pdf);
    constexpr int kMaxRows = 2000;
    const std::function<void(const QModelIndex&, int)> add = [&](const QModelIndex& parent, int depth) {
        for (int row = 0; row < bookmarks->rowCount(parent) && m_contents->count() < kMaxRows && depth < 8; ++row) {
            const QModelIndex index = bookmarks->index(row, 0, parent);
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
            const auto title = index.data(int(QPdfBookmarkModel::Role::Title));
            const auto page = index.data(int(QPdfBookmarkModel::Role::Page));
#else
            const auto title = index.data(QPdfBookmarkModel::TitleRole);
            const auto page = index.data(QPdfBookmarkModel::PageNumberRole);
#endif
            auto* item = new QListWidgetItem(QString(depth * 3, u' ') + title.toString(), m_contents);
            item->setData(Qt::UserRole, page);
            add(index, depth + 1);
        }
    };
    add({}, 0);
    if (m_contents->count() == 0) {
        for (int i = 0; i < std::min(m_pdf->pageCount(), kMaxRows); ++i) {
            auto* item = new QListWidgetItem(tr("Page %1").arg(i + 1), m_contents);
            item->setData(Qt::UserRole, i);
        }
    }
    using Navigation = std::remove_pointer_t<decltype(navigation(m_pages))>;
    connect(navigation(m_pages), &Navigation::currentPageChanged, this, [this](int page) {
        m_current = page;
        updateActions();
    });
    go(QSettings().value(positionKey(m_path), 0).toInt());
#endif
    emit loaded();
}

int BookWindow::count() const
{
#ifdef MSE_WITH_PDF
    if (m_pages) {
        return m_pdf->pageCount();
    }
#endif
    return int(m_book.chapters.size());
}

void BookWindow::go(int number, const QString& anchor)
{
    if (count() == 0) {
        return;
    }
    number = std::clamp(number, 0, count() - 1);
#ifdef MSE_WITH_PDF
    if (m_pages) {
        m_current = number;
        jump(m_pages, number);
        updateActions();
        return;
    }
#endif
    if (number != m_current) {
        const bool forward = number > m_current;
        const int wanted = number;
        while (m_book.chapters[number].html.trimmed().isEmpty() && number + (forward ? 1 : -1) >= 0 && number + (forward ? 1 : -1) < count()) {
            number += forward ? 1 : -1; // Empty places only exist for the links.
        }
        number = m_book.chapters[number].html.trimmed().isEmpty() ? wanted : number;
        m_current = number;
        m_view->setHtml(m_book.chapters[number].html);
        for (int row = 0; row < m_contents->count(); ++row) {
            if (m_contents->item(row)->data(Qt::UserRole).toInt() == number) {
                m_contents->setCurrentRow(row);
            }
        }
    }
    if (anchor.isEmpty()) {
        m_view->verticalScrollBar()->setValue(0);
    } else {
        m_view->scrollToAnchor(anchor);
    }
    updateActions();
}

bool BookWindow::find(const QString& text)
{
#ifdef MSE_WITH_PDF
    if (m_pages) {
        for (int i = 1; i <= count(); ++i) {
            const int page = (m_current + i) % count();
            if (m_pdf->getAllText(page).text().contains(text, Qt::CaseInsensitive)) {
                go(page);
                return true;
            }
        }
        return false;
    }
#endif
    if (count() == 0 || m_view->find(text)) {
        return count() > 0;
    }
    for (int i = 1; i <= count(); ++i) {
        const int chapter = (m_current + i) % count();
        if (bookText(m_book.chapters[chapter].html).contains(text, Qt::CaseInsensitive)) {
            go(chapter);
            m_view->moveCursor(QTextCursor::Start);
            return m_view->find(text);
        }
    }
    return false;
}

void BookWindow::zoom(int steps)
{
#ifdef MSE_WITH_PDF
    if (m_pages) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
        constexpr auto kCustom = QPdfView::ZoomMode::Custom;
#else
        constexpr auto kCustom = QPdfView::ZoomMode::CustomZoom;
#endif
        if (m_pages->zoomMode() != kCustom) {
            const double points = m_pdf->
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
                                  pagePointSize(m_current)
#else
                                  pageSize(m_current)
#endif
                                      .width();
            m_pages->setZoomFactor(points > 0 ? m_pages->viewport()->width() * 72.0 / logicalDpiX() / points : 1.0);
            m_pages->setZoomMode(kCustom);
        }
        m_pages->setZoomFactor(std::clamp(m_pages->zoomFactor() * (steps > 0 ? 1.15 : 1 / 1.15), 0.2, 6.0));
        return;
    }
#endif
    m_view->zoomIn(steps);
}

void BookWindow::follow(const QString& link)
{
    if (link.startsWith(QLatin1String("chapter:"))) {
        go(link.mid(8).section(u'#', 0, 0).toInt(), link.section(u'#', 1));
    } else if (link.startsWith(QLatin1String("http")) && confirm(this, tr("Open this address in the browser?"), link)) {
        QDesktopServices::openUrl(QUrl(link));
    }
}

void BookWindow::updateActions()
{
    m_previous->setEnabled(m_current > 0);
    m_next->setEnabled(m_current + 1 < count());
    m_convert->setEnabled(count() > 0);
    m_position->setText(count() > 0 ? QStringLiteral("%1 / %2").arg(m_current + 1).arg(count()) : QString());
}

void BookWindow::closeEvent(QCloseEvent* event)
{
    if (m_current > 0) {
        QSettings().setValue(positionKey(m_path), m_current);
    } else {
        QSettings().remove(positionKey(m_path));
    }
    QWidget::closeEvent(event);
}

QString freeName(const QString& source, const QString& format)
{
    const QFileInfo file(source);
    const QString suffix = bookFormat(source);
    const QString base = file.path() + u'/' + file.fileName().chopped(suffix.isEmpty() ? 0 : suffix.size() + 1);
    QString name = base + u'.' + format;
    for (int i = 2; QFileInfo::exists(name); ++i) {
        name = QStringLiteral("%1 (%2).%3").arg(base).arg(i).arg(format);
    }
    return name;
}

void offerConversion(QWidget* parent, const QStringList& paths)
{
    QStringList names;
    for (const auto& format : targetFormats()) {
        names.append(format.toUpper());
    }
    bool accepted = false;
    const QString choice = QInputDialog::getItem(parent, BookWindow::tr("Convert"), BookWindow::tr("New format. The original stays in place."), names, 0, false, &accepted);
    if (!accepted) {
        return;
    }
    runAsync(parent,
             [paths, format = choice.toLower()] {
                 QStringList lines;
                 for (const auto& path : paths) {
                     const QString target = freeName(path, format);
                     const auto done = convertBook(path, target);
                     lines.append(QFileInfo(done ? target : path).fileName() + (done ? QString() : QStringLiteral(": ") + done.error().message));
                 }
                 return lines;
             },
             [parent](const QStringList& lines) {
                 QMessageBox box(QMessageBox::Information, BookWindow::tr("Convert"), lines.join(u'\n'), QMessageBox::Ok, parent);
                 box.setTextFormat(Qt::PlainText);
                 box.exec();
             });
}

} // namespace mse
