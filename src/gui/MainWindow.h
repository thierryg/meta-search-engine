/// @file MainWindow.h
#pragma once

#include "core/Services.h"

#include <QListWidget>
#include <QMainWindow>
#include <QStackedWidget>
#include <QTimer>

namespace mse {

class LibraryPage;
class SearchPage;
class SettingsPage;
class SourcesPage;
class TrafficPage;
class CheckDialog;
class TransfersPage;

/// Navigation between the pages. It also forwards the changes of the settings.
class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(Services& services, QWidget* parent = nullptr);

    /// search, sources, transfers, library, traffic or settings.
    void showPage(const QString& name);
    void showAbout();
    void present();
    /// Verifies every connection, with a progress bar.
    void showCheck();
    [[nodiscard]] SearchPage& searchPage() { return *m_search; }

signals:
    void appearanceChanged();
    /// The window must be created again, because the texts are chosen by its constructor.
    void languageChanged();

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void onSettingChanged(const QString& key);
    /// Connects what the user enabled: the networks and the AI agents.
    void connectNetworks();

    Services& m_services;
    QTimer m_idle; ///< Frees the memory of the local model.
    QListWidget* m_navigation;
    QStackedWidget* m_pages;
    SearchPage* m_search;
    SourcesPage* m_sources;
    TransfersPage* m_transfers;
    LibraryPage* m_library;
    TrafficPage* m_traffic;
    SettingsPage* m_settings;
    CheckDialog* m_check{nullptr};
};

} // namespace mse
