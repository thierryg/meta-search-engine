#include "gui/pages/TransfersPage.h"

#include "core/Folders.h"
#include "gui/Async.h"
#include "gui/Downloading.h"
#include "gui/Texts.h"
#include "gui/dialogs/BookWindow.h"
#include "gui/widgets/FlowLayout.h"
#include "gui/widgets/ProgressDelegate.h"
#include "gui/widgets/Widgets.h"

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QMenu>

#include <algorithm>

namespace mse {

TransfersPage::TransfersPage(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    setObjectName(QStringLiteral("page"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 14);
    layout->addWidget(titleLabel(tr("Transfers")));
    m_tabs = new QTabWidget;
    m_tabs->setObjectName(QStringLiteral("tabs"));
    m_tabs->addTab(createTransfers(), tr("In progress"));
    m_tabs->addTab(createFiles(), tr("Finished files"));
    m_tabs->addTab(createServers(), tr("eD2k and Kad"));
    layout->addWidget(m_tabs, 1);
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &TransfersPage::refreshTransfers);
    applySettings();
}

QWidget* TransfersPage::createTransfers()
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 12, 0, 0);
    auto* top = new QHBoxLayout;
    m_link = new QLineEdit;
    m_link->setPlaceholderText(tr("Paste an ed2k or magnet link, or the address of a torrent or of a file"));
    connect(m_link, &QLineEdit::returnPressed, this, &TransfersPage::addLink);
    top->addWidget(m_link, 1);
    top->addWidget(iconButton(QStringLiteral("add"), tr("Add"), this, [this] { addLink(); }));
    layout->addLayout(top);
    m_transfers = columnList({tr("Name"), tr("Progress"), tr("State"), tr("Downloaded"), tr("Size"), tr("Speed"), tr("Peers"), tr("Network")});
    m_transfers->setObjectName(QStringLiteral("transfers"));
    m_transfers->setItemDelegateForColumn(1, new ProgressDelegate(m_transfers));
    m_transfers->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_transfers, &QTreeWidget::itemSelectionChanged, this, &TransfersPage::updateActions);
    connect(m_transfers, &QTreeWidget::itemDoubleClicked, this, [this] { showSelected(); });
    connect(m_transfers, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& position) {
        QMenu menu;
        for (auto* button : {m_pause, m_resume, m_show, m_remove}) {
            if (button->isEnabled()) {
                menu.addAction(button->icon(), button->text(), button, &QPushButton::click);
            }
        }
        if (!menu.isEmpty()) {
            menu.exec(m_transfers->viewport()->mapToGlobal(position));
        }
    });
    layout->addWidget(m_transfers, 1);
    auto* row = new QHBoxLayout;
    auto* actions = new FlowLayout(8); // On two lines in a small window.
    row->addLayout(actions, 1);
    m_pause = iconButton(QStringLiteral("pause"), tr("Pause"), this, [this] { control(&Downloads::pause); });
    m_pause->setObjectName(QStringLiteral("pauseButton"));
    m_resume = iconButton(QStringLiteral("play"), tr("Resume"), this, [this] { control(&Downloads::resume); });
    m_resume->setObjectName(QStringLiteral("resumeButton"));
    m_show = iconButton(QStringLiteral("folder"), tr("Show in the file manager"), this, [this] { showSelected(); });
    m_remove = iconButton(QStringLiteral("remove"), tr("Remove"), this, [this] { removeSelected(); });
    m_remove->setObjectName(QStringLiteral("removeButton"));
    m_clean = new QPushButton(tr("Clear the complete ones"));
    m_clean->setObjectName(QStringLiteral("cleanButton"));
    connect(m_clean, &QPushButton::clicked, this, [this] {
        QStringList ids;
        for (const auto& transfer : std::as_const(m_list)) {
            if (transfer.state == TransferState::Finished) {
                ids.append(transfer.id);
            }
        }
        control(&Downloads::remove, ids);
    });
    for (auto* button : {m_pause, m_resume, m_show, m_remove}) {
        actions->addWidget(button);
    }
    row->addWidget(m_clean);
    row->addWidget(selectionButtons(m_transfers));
    layout->addLayout(row);
    m_transferStatus = mutedLabel();
    layout->addWidget(m_transferStatus);
    updateActions();
    return page;
}

QWidget* TransfersPage::createFiles()
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 12, 0, 0);
    auto* top = new QHBoxLayout;
    m_folder = mutedLabel();
    top->addWidget(m_folder, 1);
    auto* open = iconButton(QStringLiteral("folder"), tr("Open the folder"), this,
                            [this] { reveal(m_services.settings().finishedFolder()); });
    open->setObjectName(QStringLiteral("openFolder"));
    top->addWidget(iconButton(QStringLiteral("book"), tr("Open a book…"), this, [this] {
        QStringList filters;
        for (const auto& format : readableBooks() + QStringList{QStringLiteral("pdf")}) {
            filters.append(QStringLiteral("*.") + format);
        }
        const QString path = QFileDialog::getOpenFileName(this, tr("Open a book…"), m_services.settings().finishedFolder(), tr("Books (%1)").arg(filters.join(u' ')));
        if (!path.isEmpty()) {
            BookWindow::open(this, path);
        }
    }));
    top->addWidget(open);
    layout->addLayout(top);
    m_files.setReadOnly(true);
    m_fileView = new QTreeView;
    m_fileView->setObjectName(QStringLiteral("files"));
    m_fileView->setModel(&m_files);
    m_fileView->setSortingEnabled(true);
    m_fileView->sortByColumn(3, Qt::DescendingOrder);
    m_fileView->setColumnWidth(0, 420);
    // A book opens in the program. Any other file is shown, never executed.
    connect(m_fileView, &QTreeView::doubleClicked, this, [this](const QModelIndex& index) {
        const QString path = m_files.filePath(index);
        if (!m_files.isDir(index)) {
            bookFormat(path).isEmpty() ? reveal(path) : BookWindow::open(this, path);
        }
    });
    layout->addWidget(m_fileView, 1);
    auto* row = new QHBoxLayout;
    auto* actions = new FlowLayout(8); // On two lines in a small window.
    row->addLayout(actions, 1);
    auto* show = iconButton(QStringLiteral("open"), tr("Show in the file manager"), this, [this] { reveal(selectedFiles().value(0)); });
    auto* read = iconButton(QStringLiteral("book"), tr("Read"), this, [this] { BookWindow::open(this, selectedBooks().value(0)); });
    read->setObjectName(QStringLiteral("readButton"));
    auto* convert = iconButton(QStringLiteral("convert"), tr("Convert…"), this, [this] { offerConversion(this, selectedBooks()); });
    convert->setObjectName(QStringLiteral("convertButton"));
    auto* copy = iconButton(QStringLiteral("copy"), tr("Copy the paths"), this,
                            [this] { QApplication::clipboard()->setText(selectedFiles().join(u'\n')); });
    auto* trash = iconButton(QStringLiteral("remove"), tr("Move to the trash"), this, [this] { trashFiles(); });
    trash->setObjectName(QStringLiteral("trashButton"));
    for (auto* button : {read, convert, show, copy, trash}) {
        button->setEnabled(false);
        actions->addWidget(button);
    }
    row->addWidget(selectionButtons(m_fileView));
    layout->addLayout(row);
    connect(m_fileView->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this, read, convert, show, copy, trash] {
        const bool any = m_fileView->selectionModel()->hasSelection();
        for (auto* button : {show, copy, trash}) {
            button->setEnabled(any);
        }
        const bool books = !selectedBooks().isEmpty();
        read->setEnabled(books);
        convert->setEnabled(books);
    });
    return page;
}

QWidget* TransfersPage::createServers()
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 12, 0, 0);
    auto* connection = new QHBoxLayout;
    m_connect = iconButton(QStringLiteral("network"), {}, this, [this] { toggleConnection(); });
    m_connect->setObjectName(QStringLiteral("connectButton"));
    m_connection = mutedLabel();
    m_connection->setObjectName(QStringLiteral("connection"));
    connection->addWidget(m_connect);
    connection->addWidget(m_connection, 1);
    layout->addLayout(connection);
    layout->addWidget(mutedLabel(tr("Lists of eD2k servers. They are downloaded, verified and merged for the first connection.")));
    m_lists = columnList({tr("List"), tr("Address"), tr("Result")});
    m_lists->setObjectName(QStringLiteral("serverLists"));
    m_lists->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_lists->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    connect(m_lists, &QTreeWidget::itemChanged, this, [this] {
        if (!m_filling) {
            saveServerLists();
        }
    });
    layout->addWidget(m_lists, 1);
    auto* row = new QHBoxLayout;
    auto* actions = new FlowLayout(8); // On two lines in a small window.
    row->addLayout(actions, 1);
    m_downloadServers = iconButton(QStringLiteral("refresh"), tr("Download the lists"), this, [this] { downloadServers(); });
    m_install = iconButton(QStringLiteral("download"), tr("Add these servers"), this, [this] { installServers(); });
    m_install->setEnabled(false);
    actions->addWidget(m_downloadServers);
    actions->addWidget(m_install);
    actions->addWidget(iconButton(QStringLiteral("add"), tr("Add a list"), this, [this] {
        const QString url = QInputDialog::getText(this, tr("Add a list"), tr("Address of a server.met file or of a page with ed2k links")).trimmed();
        const QUrl address(url);
        if (!url.isEmpty() && address.isValid() && !address.host().isEmpty()) {
            auto settings = m_services.settings();
            settings.serverLists.append({address.host(), url, true, {}});
            static_cast<void>(m_services.setSettings(settings));
            fillServerLists();
        }
    }));
    actions->addWidget(iconButton(QStringLiteral("remove"), tr("Delete"), this, [this] {
        qDeleteAll(m_lists->selectedItems());
        saveServerLists();
    }));
    row->addWidget(selectionButtons(m_lists, [this](bool all) {
        checkAll(m_lists, all);
        saveServerLists();
    }));
    layout->addLayout(row);
    m_serverStatus = mutedLabel();
    layout->addWidget(m_serverStatus);
    fillServerLists();
    return page;
}

QStringList TransfersPage::selectedFiles() const
{
    QStringList paths;
    for (const auto& index : m_fileView->selectionModel()->selectedRows()) {
        paths.append(m_files.filePath(index));
    }
    return paths;
}

QStringList TransfersPage::selectedBooks() const
{
    QStringList books = selectedFiles();
    books.removeIf([](const QString& path) { return bookFormat(path).isEmpty() || QFileInfo(path).isDir(); });
    return books;
}

void TransfersPage::trashFiles()
{
    const QStringList paths = selectedFiles();
    if (paths.isEmpty() || !confirm(this, tr("Move the selected files to the trash? (%1)").arg(paths.size()))) {
        return;
    }
    QStringList failures;
    for (const auto& path : paths) {
        // A file can already have left with its folder, which was selected too.
        if (QFileInfo::exists(path) && !QFile::moveToTrash(path)) {
            failures.append(path);
        }
    }
    if (!failures.isEmpty()) {
        showError(this, tr("These files could not be moved to the trash:") + u'\n' + failures.join(u'\n'));
    }
}

void TransfersPage::applySettings()
{
    const Settings settings = m_services.settings();
    m_folder->setText(settings.finishedFolder());
    m_fileView->setRootIndex(m_files.setRootPath(settings.finishedFolder()));
    m_connect->setText(settings.ed2kEnabled ? tr("Disconnect") : tr("Connect"));
    if (isVisible()) {
        refreshTransfers();
    }
}

void TransfersPage::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refreshTransfers();
    m_timer.start();
}

void TransfersPage::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    m_timer.stop();
}

void TransfersPage::refreshTransfers()
{
    if (std::exchange(m_refreshing, true)) {
        return; // The previous request has not finished.
    }
    using State = std::pair<QList<Transfer>, Ed2kStatus>;
    runAsync(this, [&downloads = m_services.downloads()]() -> State { return {downloads.transfers(), downloads.ed2k().status()}; },
             [this](const State& state) {
                 m_refreshing = false;
                 displayTransfers(state.first);
                 displayConnection(state.second);
             });
}

void TransfersPage::displayTransfers(QList<Transfer> transfers)
{
    std::ranges::stable_sort(transfers, {}, &Transfer::isComplete); // The unfinished ones first.
    m_list = std::move(transfers);
    // The rows are updated in place, else the selection and the scroll position would be lost.
    QHash<QString, QTreeWidgetItem*> rows;
    for (int i = 0; i < m_transfers->topLevelItemCount(); ++i) {
        rows.insert(m_transfers->topLevelItem(i)->data(0, Qt::UserRole).toString(), m_transfers->topLevelItem(i));
    }
    int complete = 0;
    for (int i = 0; i < m_list.size(); ++i) {
        const Transfer& transfer = m_list[i];
        complete += transfer.isComplete() ? 1 : 0;
        auto* item = rows.take(transfer.id);
        if (!item) {
            item = addRow(m_transfers, {}, transfer.id);
            for (const int column : {3, 4, 5, 6}) {
                item->setTextAlignment(column, int(Qt::AlignRight | Qt::AlignVCenter));
            }
        }
        if (const int row = m_transfers->indexOfTopLevelItem(item); row != i) {
            const bool selected = item->isSelected();
            m_transfers->insertTopLevelItem(i, m_transfers->takeTopLevelItem(row));
            item->setSelected(selected);
        }
        const qint64 speed = transfer.isComplete() ? transfer.uploadSpeed : transfer.downloadSpeed;
        const QStringList texts{transfer.name,
                                QStringLiteral("%1 %").arg(QLocale().toString(transfer.progress() * 100, 'f', 1)),
                                Texts::transferState(transfer.state),
                                formatSize(transfer.done),
                                formatSize(transfer.size),
                                speed > 0 ? (transfer.isComplete() ? QStringLiteral("↑ ") : QString()) + formatSize(speed) + QStringLiteral("/s") : QString(),
                                transfer.peers >= 0 ? QString::number(transfer.peers) : QString(),
                                Texts::protocol(transfer.protocol)};
        for (int column = 0; column < texts.size(); ++column) {
            item->setText(column, texts[column]);
        }
        item->setData(1, Qt::UserRole, transfer.progress());
        item->setToolTip(0, transfer.name.toHtmlEscaped());
        item->setToolTip(2, transfer.error.toHtmlEscaped());
    }
    qDeleteAll(rows); // Removed since the last time.
    m_transferStatus->setText(m_list.isEmpty() ? tr("No download. Select a result on the page Search, or paste a link.")
                                               : tr("In progress: %1. Complete: %2.").arg(m_list.size() - complete).arg(complete));
    m_tabs->setTabText(0, m_list.size() > complete ? tr("In progress (%1)").arg(m_list.size() - complete) : tr("In progress"));
    m_clean->setEnabled(complete > 0);
    updateActions();
}

void TransfersPage::displayConnection(const Ed2kStatus& state)
{
    QStringList lines;
    if (!m_services.settings().ed2kEnabled) {
        lines.append(tr("Not connected. The searches and the downloads on eD2k and Kad need this connection."));
    } else if (!state.running) {
        lines.append(tr("The engine starts…"));
    } else {
        lines.append(state.connected ? tr("Server: %1").arg(state.server) + (state.lowId ? tr(" (low ID)") : QString())
                                     : tr("Servers: connecting (%1 known)").arg(state.servers));
        lines.append(state.kadConnected ? tr("Kad: connected, about %1 users").arg(QLocale().toString(state.kadUsers)) : tr("Kad: connecting"));
    }
    m_connection->setText(lines.join(QStringLiteral("   ·   ")));
}

void TransfersPage::toggleConnection()
{
    if (m_services.settings().ed2kEnabled) {
        Settings settings = m_services.settings();
        settings.ed2kEnabled = false;
        static_cast<void>(m_services.setSettings(settings)); // Leaves the networks.
    } else {
        if (!allowEd2k(this, m_services)) {
            return;
        }
        connectEd2k();
    }
    applySettings();
}

void TransfersPage::connectEd2k()
{
    m_connect->setEnabled(false);
    runAsync(this, [&downloads = m_services.downloads()] { return downloads.connectEd2k(); }, [this](const Status& status) {
        m_connect->setEnabled(true);
        if (!status) {
            showError(this, Texts::error(status.error()));
        }
        refreshTransfers();
    });
}

QStringList TransfersPage::selectedIds() const
{
    QStringList ids;
    for (const auto* item : m_transfers->selectedItems()) {
        ids.append(item->data(0, Qt::UserRole).toString());
    }
    return ids;
}

void TransfersPage::updateActions()
{
    const QStringList ids = selectedIds();
    const auto any = [this, &ids](auto condition) {
        return std::ranges::any_of(m_list, [&](const Transfer& transfer) { return ids.contains(transfer.id) && condition(transfer); });
    };
    const auto stopped = [](const Transfer& transfer) { return transfer.state == TransferState::Paused || transfer.state == TransferState::Failed; };
    m_pause->setEnabled(any([&](const Transfer& transfer) { return transfer.state != TransferState::Finished && !stopped(transfer); }));
    m_resume->setEnabled(any(stopped));
    m_show->setEnabled(any([](const Transfer& transfer) { return !transfer.path.isEmpty(); }));
    m_remove->setEnabled(!ids.isEmpty());
}

void TransfersPage::control(Status (Downloads::*action)(const QString&), const QStringList& ids)
{
    runAsync(this,
             [&downloads = m_services.downloads(), action, ids] {
                 Status first;
                 for (const auto& id : ids) {
                     if (const auto done = (downloads.*action)(id); !done && first) {
                         first = done;
                     }
                 }
                 return first;
             },
             [this](const Status& status) {
                 if (!status) {
                     showError(this, Texts::error(status.error()));
                 }
                 refreshTransfers();
             });
}

void TransfersPage::control(Status (Downloads::*action)(const QString&))
{
    control(action, selectedIds());
}

void TransfersPage::removeSelected()
{
    const QStringList ids = selectedIds();
    const bool unfinished = std::ranges::any_of(m_list, [&ids](const Transfer& transfer) { return ids.contains(transfer.id) && !transfer.isComplete(); });
    if (!unfinished || confirm(this, tr("Cancel these downloads?"), tr("The part already downloaded is deleted. The complete files stay on the disk."))) {
        control(&Downloads::remove, ids);
    }
}

void TransfersPage::showSelected()
{
    const QStringList ids = selectedIds();
    for (const auto& transfer : std::as_const(m_list)) {
        if (ids.contains(transfer.id) && !transfer.path.isEmpty()) {
            reveal(transfer.path);
            return;
        }
    }
}

void TransfersPage::addLink()
{
    if (m_link->text().trimmed().isEmpty()) {
        return;
    }
    const QUrl link = parseLink(m_link->text());
    if (!link.isValid() || link.scheme().isEmpty()) {
        showError(this, tr("This link is not valid."));
        return;
    }
    startDownloads(this, m_services, {{link, {}}}, [this](const Status& status) {
        if (!status) {
            showError(this, Texts::error(status.error()));
            return;
        }
        m_link->clear();
        refreshTransfers();
    });
}

void TransfersPage::reveal(const QString& path)
{
    if (const auto shown = revealInFileManager(m_services.settings().fileManager, path); !shown) {
        showError(this, Texts::error(shown.error()));
    }
}

void TransfersPage::fillServerLists()
{
    m_filling = true;
    m_lists->clear();
    for (const auto& list : m_services.settings().serverLists) {
        const auto [state, color] = Texts::watch(m_services.watcher().record(list.url));
        auto* item = addRow(m_lists, {list.name, list.url, {}}, list.note);
        item->setForeground(2, color);
        item->setCheckState(0, list.enabled ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(0, list.note.toHtmlEscaped());
        item->setText(2, list.enabled ? state : list.note);
    }
    m_filling = false;
}

void TransfersPage::saveServerLists()
{
    auto settings = m_services.settings();
    settings.serverLists.clear();
    for (int i = 0; i < m_lists->topLevelItemCount(); ++i) {
        const auto* item = m_lists->topLevelItem(i);
        settings.serverLists.append({item->text(0), item->text(1), item->checkState(0) == Qt::Checked,
                                     item->data(0, Qt::UserRole).toString()});
    }
    if (const auto saved = m_services.setSettings(settings); !saved) {
        showError(this, Texts::error(saved.error()));
    }
}

void TransfersPage::downloadServers()
{
    m_downloadServers->setEnabled(false);
    m_serverStatus->setText(tr("Downloading…"));
    runAsync(this,
             [this, lists = m_services.settings().serverLists] { return ServerListSync(m_services.http()).download(lists); },
             [this](const ServerListSync::Report& report) {
                 m_filling = true;
                 for (const auto& outcome : report.outcomes) {
                     for (auto* item : m_lists->findItems(outcome.name, Qt::MatchExactly)) {
                         item->setText(2, outcome.error.isEmpty() ? tr("%1 servers").arg(outcome.servers) : outcome.error);
                     }
                 }
                 m_filling = false;
                 m_servers = report.servers;
                 m_downloadServers->setEnabled(true);
                 m_install->setEnabled(!m_servers.isEmpty());
                 m_serverStatus->setText(tr("%1 different servers found.").arg(m_servers.size()));
             });
}

void TransfersPage::installServers()
{
    if (!allowEd2k(this, m_services) ||
        !confirm(this, tr("Add %1 servers?").arg(m_servers.size()), tr("Anyone can run an eD2k server. A server sees your address and your searches."))) {
        return;
    }
    m_install->setEnabled(false);
    runAsync(this, [&downloads = m_services.downloads(), servers = m_servers] { return downloads.ed2k().addServers(servers); }, [this](const Result<int>& result) {
        m_install->setEnabled(true);
        m_serverStatus->setText(result ? tr("%1 new servers.").arg(*result) : Texts::error(result.error()));
    });
}

} // namespace mse
