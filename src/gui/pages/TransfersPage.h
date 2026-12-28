/// @file TransfersPage.h
#pragma once

#include "core/Services.h"

#include <QFileSystemModel>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <QTreeView>
#include <QTreeWidget>

namespace mse {

/// Downloads in progress, finished files, and connection to the eD2k and Kad networks.
class TransfersPage final : public QWidget
{
    Q_OBJECT

public:
    explicit TransfersPage(Services& services, QWidget* parent = nullptr);

    void applySettings();
    /// Connects to eD2k and Kad, which the user has accepted.
    void connectEd2k();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    [[nodiscard]] QWidget* createTransfers();
    [[nodiscard]] QWidget* createFiles();
    [[nodiscard]] QWidget* createServers();
    void refreshTransfers();
    void displayTransfers(QList<Transfer> transfers);
    void displayConnection(const Ed2kStatus& state);
    void toggleConnection();
    [[nodiscard]] QStringList selectedIds() const;
    void updateActions();
    [[nodiscard]] QStringList selectedFiles() const;
    [[nodiscard]] QStringList selectedBooks() const;
    void trashFiles();
    /// Applies an action to downloads, by default to the selected ones.
    void control(Status (Downloads::*action)(const QString&), const QStringList& ids);
    void control(Status (Downloads::*action)(const QString&));
    void removeSelected();
    void showSelected();
    void addLink();
    void reveal(const QString& path);
    void fillServerLists();
    void saveServerLists();
    void downloadServers();
    void installServers();

    Services& m_services;
    QTimer m_timer;
    bool m_refreshing{false};
    QTabWidget* m_tabs;
    QList<Transfer> m_list; ///< Rows of m_transfers.
    QTreeWidget* m_transfers;
    QPushButton* m_pause;
    QPushButton* m_resume;
    QPushButton* m_show;
    QPushButton* m_remove;
    QPushButton* m_clean;
    QPushButton* m_connect;
    QLabel* m_connection;
    QLabel* m_transferStatus;
    QLineEdit* m_link;
    QFileSystemModel m_files;
    QTreeView* m_fileView;
    QLabel* m_folder;
    QTreeWidget* m_lists;
    QLabel* m_serverStatus;
    QPushButton* m_install;
    QPushButton* m_downloadServers;
    QList<Ed2kServer> m_servers;
    bool m_filling{false};
};

} // namespace mse
