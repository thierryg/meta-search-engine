#include "gui/pages/LibraryPage.h"

#include "gui/dialogs/NetworkReader.h"

#include "core/AddressPolicy.h"
#include "gui/Downloading.h"
#include "gui/Texts.h"
#include "gui/widgets/FlowLayout.h"
#include "gui/widgets/Widgets.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QHeaderView>
#include <QLocale>
#include <QTabWidget>

namespace mse {
namespace {

constexpr int kIdentifier = Qt::UserRole + 1; ///< Entry of the history.

} // namespace

LibraryPage::LibraryPage(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    setObjectName(QStringLiteral("page"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 14);
    layout->addWidget(titleLabel(tr("History and favorites")));
    auto* tabs = new QTabWidget;
    const auto tab = [tabs](QTreeWidget* list, const QString& name, const QList<QPushButton*>& buttons) {
        auto* page = new QWidget;
        auto* content = new QVBoxLayout(page);
        content->setContentsMargins(0, 12, 0, 0);
        content->addWidget(list, 1);
        auto* row = new QHBoxLayout;
        auto* actions = new FlowLayout(8); // On two lines in a small window.
        row->addLayout(actions, 1);
        for (auto* button : buttons) {
            actions->addWidget(button);
        }
        row->addWidget(selectionButtons(list));
        content->addLayout(row);
        tabs->addTab(page, name);
    };
    m_history = columnList({tr("Search"), tr("Results"), tr("Date")});
    m_history->setObjectName(QStringLiteral("history"));
    connect(m_history, &QTreeWidget::itemActivated, this, [this](const QTreeWidgetItem* item) {
        emit searchRequested(SearchQuery::fromJson(item->data(0, Qt::UserRole).toJsonObject()));
    });
    auto* forget = iconButton(QStringLiteral("remove"), tr("Delete the selection"), this, [this] {
        QList<qint64> ids;
        for (const auto* item : m_history->selectedItems()) {
            ids.append(item->data(0, kIdentifier).toLongLong());
        }
        static_cast<void>(m_services.database()->deleteHistory(ids));
        refresh();
    });
    forget->setObjectName(QStringLiteral("forgetButton"));
    auto* again = iconButton(QStringLiteral("refresh"), tr("Search again"), this, [this] {
        if (const auto* item = m_history->currentItem()) {
            emit searchRequested(SearchQuery::fromJson(item->data(0, Qt::UserRole).toJsonObject()));
        }
    });
    again->setObjectName(QStringLiteral("againButton"));
    tab(m_history, tr("History"), {again, forget, iconButton(QStringLiteral("remove"), tr("Delete the history"), this, [this] {
        if (m_services.database() && confirm(this, tr("Delete the whole history?"), tr("The links of the torrents are deleted too."))) {
            static_cast<void>(m_services.database()->clearHistory());
            refresh();
        }
    })});
    m_torrents = columnList({tr("Name"), tr("Link"), tr("Size"), tr("Source"), tr("State"), tr("Date")});
    m_torrents->setObjectName(QStringLiteral("torrents"));
    m_torrents->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_torrents->setTextElideMode(Qt::ElideRight);
    const auto download = [this] {
        QList<DownloadRequest> requests;
        for (const auto* item : m_torrents->selectedItems()) {
            requests.append({item->data(0, Qt::UserRole).toUrl(), item->text(0)});
        }
        if (!requests.isEmpty()) {
            startDownloads(this, m_services, requests, [this](const Status& status) {
                if (!status) {
                    showError(this, Texts::error(status.error()));
                }
                refreshTorrents();
            });
        }
    };
    connect(m_torrents, &QTreeWidget::itemActivated, this, download);
    auto* load = iconButton(QStringLiteral("download"), tr("Download"), this, download);
    auto* copy = iconButton(QStringLiteral("copy"), tr("Copy the link"), this, [this] {
        QStringList links;
        for (const auto* item : m_torrents->selectedItems()) {
            links.append(item->text(1));
        }
        QApplication::clipboard()->setText(links.join(u'\n'));
    });
    copy->setObjectName(QStringLiteral("copyLinks"));
    auto* erase = iconButton(QStringLiteral("remove"), tr("Delete the selection"), this, [this] {
        QList<QUrl> links;
        for (const auto* item : m_torrents->selectedItems()) {
            links.append(item->data(0, Qt::UserRole).toUrl());
        }
        static_cast<void>(m_services.database()->deleteTorrents(links));
        refreshTorrents();
    });
    erase->setObjectName(QStringLiteral("deleteLinks"));
    tab(m_torrents, tr("Torrents"), {load, copy, erase});
    m_favorites = columnList({tr("Title"), tr("Source"), tr("Date")});
    connect(m_favorites, &QTreeWidget::itemActivated, this, [this](const QTreeWidgetItem* item) {
        const QUrl url = item->data(0, Qt::UserRole).toUrl();
        if (!NetworkReader::open(this, m_services, url)) {
            QDesktopServices::openUrl(url);
        }
    });
    auto* remove = iconButton(QStringLiteral("remove"), tr("Remove from the favorites"), this, [this] {
        for (const auto* item : m_favorites->selectedItems()) {
            static_cast<void>(m_services.database()->removeFavorite(item->data(0, Qt::UserRole).toUrl()));
        }
        refresh();
    });
    tab(m_favorites, tr("Favorites"), {remove});
    for (const auto& [list, button] : {std::pair{m_history, again}, std::pair{m_history, forget}, std::pair{m_torrents, load}, std::pair{m_torrents, copy},
                                       std::pair{m_torrents, erase}, std::pair{m_favorites, remove}}) {
        const auto update = [list, button] { button->setEnabled(!list->selectedItems().isEmpty()); };
        connect(list, &QTreeWidget::itemSelectionChanged, button, update);
        update();
    }
    layout->addWidget(tabs, 1);
    refresh();
}

void LibraryPage::showEvent(QShowEvent* event)
{
    refreshTorrents();
    QWidget::showEvent(event);
}

void LibraryPage::refreshTorrents()
{
    m_torrents->clear();
    if (!m_services.database()) {
        return;
    }
    for (const auto& each : m_services.database()->torrents().value_or(QList<TorrentLink>())) {
        const QString link = (each.magnet.isEmpty() ? each.link : each.magnet).toString(QUrl::FullyEncoded);
        auto* row = addRow(m_torrents, {each.title, link, formatSize(each.size), each.source, each.downloaded ? tr("Downloaded") : tr("Found"), QLocale().toString(each.date, QLocale::ShortFormat)}, each.link);
        row->setToolTip(0, each.title);
        row->setToolTip(1, link.left(500));
    }
}

void LibraryPage::refresh()
{
    refreshTorrents();
    m_history->clear();
    m_favorites->clear();
    if (!m_services.database()) {
        return;
    }
    const auto date = [](const QDateTime& value) { return QLocale().toString(value, QLocale::ShortFormat); };
    for (const auto& entry : m_services.database()->history().value_or(QList<HistoryEntry>())) {
        QStringList filters{entry.query.text};
        for (const auto category : allCategories()) {
            if (entry.query.categories.testFlag(category)) {
                filters.append(Texts::category(category));
            }
        }
        for (const auto group : allGroups()) {
            if (entry.query.groups.contains(groupId(group))) {
                filters.append(Texts::family(group));
            }
        }
        addRow(m_history, {filters.join(QStringLiteral("  ·  ")), QString::number(entry.results), date(entry.date)}, entry.query.toJson())
            ->setData(0, kIdentifier, entry.id);
    }
    for (const auto& favorite : m_services.database()->favorites().value_or(QList<Favorite>())) {
        addRow(m_favorites, {favorite.title, favorite.source, date(favorite.date)}, favorite.url);
    }
}

} // namespace mse
