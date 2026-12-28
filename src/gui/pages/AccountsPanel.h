/// @file AccountsPanel.h
/// Accounts of the sites, in the settings.
#pragma once

#include "core/Services.h"

#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>

namespace mse {

/// Adds a search engine of torrents, with its account.
class SiteDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit SiteDialog(bool persistent, QWidget* parent = nullptr);

    [[nodiscard]] Source source() const;
    [[nodiscard]] Credentials credentials() const;
    void accept() override;

private:
    void updateFields();

    QString m_id;
    QLineEdit* m_name;
    QLineEdit* m_url;
    QComboBox* m_access;
    QLineEdit* m_page;
    QLineEdit* m_user;
    QLineEdit* m_password;
    QLabel* m_problem;
    QFormLayout* m_form;
};

/// List of the sources that need an account: user name, state, test. The passwords are never
/// displayed.
class AccountsPanel final : public QWidget
{
    Q_OBJECT

public:
    explicit AccountsPanel(Services& services, QWidget* parent = nullptr);

    void refresh();

protected:
    void showEvent(QShowEvent* event) override;

private:
    [[nodiscard]] QList<Source> selected(bool withAccount = false) const;
    void addSite();
    void editAccount();
    void testAccount();
    void forgetAccount();
    void updateButtons();

    Services& m_services;
    QTreeWidget* m_list;
    QPushButton* m_edit;
    QPushButton* m_test;
    QPushButton* m_forget;
    QHash<QString, QString> m_states; ///< Outcome of the last test of each source.
};

} // namespace mse
