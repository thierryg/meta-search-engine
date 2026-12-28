/// @file CheckDialog.h
#pragma once

#include "core/SystemCheck.h"

#include <QCheckBox>
#include <QDialog>
#include <QHash>
#include <QLabel>
#include <QProgressBar>
#include <QTimer>
#include <QTreeWidget>

namespace mse {

class Switch;

/// Verification of the connections with a progress bar. It does not block the program: a search
/// can start before its end.
class CheckDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit CheckDialog(Services& services, QWidget* parent = nullptr);

    void start();
    [[nodiscard]] SystemCheck& check() { return m_check; }

signals:
    /// The user switched a network or an agent on or off.
    void choiceChanged();

private:
    void display();
    /// Adds the switch of a line that the user can choose.
    void addSwitch(QTreeWidgetItem* line, const SystemCheck::Item& item);
    /// Saves a choice, after the agreement that the network needs. Returns false when it was refused.
    [[nodiscard]] bool choose(const SystemCheck::Item& item, bool on);

    Services& m_services;
    SystemCheck m_check;
    QProgressBar* m_progress;
    QLabel* m_summary;
    QTreeWidget* m_list;
    QHash<int, Switch*> m_switches; ///< By position of the line.
    QPushButton* m_again;
    QCheckBox* m_atStart;
    QTimer m_refresh; ///< The states follow the connections while the window is open.
};

} // namespace mse
