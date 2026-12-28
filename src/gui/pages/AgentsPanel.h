/// @file AgentsPanel.h
/// AI agents: choice, keys, models and connection.
#pragma once

#include "core/Services.h"

#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>

namespace mse {

/// Creates an agent of the user, or changes the model and the key of a known one.
class AgentDialog final : public QDialog
{
    Q_OBJECT

public:
    /// A null `agent` creates a new one. `models` are the names that its server gave.
    AgentDialog(const Source* agent, const QString& key, const QStringList& models, bool persistent, QWidget* parent = nullptr);

    [[nodiscard]] Source agent() const;
    [[nodiscard]] QString key() const { return m_key->text().trimmed(); }
    void accept() override;

private:
    void updateFields();

    Source m_agent;
    QLineEdit* m_name;
    QComboBox* m_protocol;
    QLineEdit* m_url;
    QComboBox* m_model;
    QLineEdit* m_key;
    QLabel* m_problem;
};

/// List of the agents, with the state of each connection.
class AgentsPanel final : public QWidget
{
    Q_OBJECT

public:
    explicit AgentsPanel(Services& services, QWidget* parent = nullptr);

    void refresh();

protected:
    void showEvent(QShowEvent* event) override;

private:
    [[nodiscard]] QList<Source> selected() const;
    void edit(bool create);
    void check();
    void forget();
    void setEnabled(const QStringList& ids, bool enabled);
    void updateButtons();

    Services& m_services;
    QTreeWidget* m_list;
    QPushButton* m_edit;
    QPushButton* m_check;
    QPushButton* m_page;
    QPushButton* m_forget;
    bool m_filling{false};
};

} // namespace mse
