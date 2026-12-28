/// @file SourcesPage.h
#pragma once

#include "core/Services.h"
#include "gui/widgets/SourceTree.h"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>

namespace mse {

/// Catalog of the sources: the families at left, the sources of the chosen family at right, with
/// their edition, accounts, verification and synchronization.
class SourcesPage final : public QWidget
{
    Q_OBJECT

public:
    explicit SourcesPage(Services& services, QWidget* parent = nullptr);

    void refresh();
    void showGroup(SourceGroup group);
    /// Downloads the catalogs, and the servers when the settings ask for it.
    void synchronize();

signals:
    /// The choice of the sources, or an agreement, changed.
    void changed();
    /// The user accepted a network, which must now be connected.
    void ed2kRequested();
    void torRequested();

protected:
    void showEvent(QShowEvent* event) override;

private:
    void updateFamily();
    void updateActions();
    void updateStatus();
    void connectFamily();
    void edit(bool create);
    void editAccount();
    void removeSelected();
    void inspectDomain();
    /// Asks the enabled sites of the family, and the selected one, if they still answer.
    void checkSites();
    void exportStates();
    void updateCheck();
    /// Family chosen at left. Empty for all.
    [[nodiscard]] std::optional<SourceGroup> group() const;

    Services& m_services;
    QListWidget* m_families;
    QLabel* m_title;
    QLabel* m_explanation;
    QPushButton* m_connect;
    QLineEdit* m_filter;
    QCheckBox* m_onlyEnabled;
    SourceTree* m_tree;
    QLabel* m_status;
    QPushButton* m_edit;
    QPushButton* m_remove;
    QPushButton* m_account;
    QPushButton* m_domain;
    QPushButton* m_sync;
    QPushButton* m_check;
};

} // namespace mse
