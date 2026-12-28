/// @file LibraryPage.h
#pragma once

#include "core/Services.h"

#include <QTreeWidget>
#include <QWidget>

namespace mse {

/// History of the searches, links of the torrents, and favorites.
class LibraryPage final : public QWidget
{
    Q_OBJECT

public:
    explicit LibraryPage(Services& services, QWidget* parent = nullptr);

    void refresh();

signals:
    void searchRequested(const mse::SearchQuery& query);

protected:
    /// The searches and the downloads add torrents.
    void showEvent(QShowEvent* event) override;

private:
    void refreshTorrents();

    Services& m_services;
    QTreeWidget* m_history;
    QTreeWidget* m_torrents;
    QTreeWidget* m_favorites;
};

} // namespace mse
