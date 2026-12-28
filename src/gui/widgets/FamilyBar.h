/// @file FamilyBar.h
#pragma once

#include "core/Services.h"

#include <QHash>
#include <QToolButton>
#include <QWidget>

namespace mse {

/// Choice of the families that a search uses: one button for each, which shows how many of its
/// sources are enabled. Its arrow opens the list of these sources.
class FamilyBar final : public QWidget
{
    Q_OBJECT

public:
    explicit FamilyBar(Services& services, QWidget* parent = nullptr);

    /// Identifiers of the chosen families. Empty for everywhere.
    [[nodiscard]] QStringList selected() const;
    void setSelected(const QStringList& groups);
    /// Asks for the agreements that the chosen families need. Returns false after a refusal.
    [[nodiscard]] bool allowSelected();
    /// Displays the numbers and the states again.
    void refresh();

signals:
    void changed();
    void manageRequested(mse::SourceGroup group);

private:
    [[nodiscard]] QMenu* createPicker(SourceGroup group);
    void onClicked(SourceGroup group);

    Services& m_services;
    QToolButton* m_everywhere;
    QHash<SourceGroup, QToolButton*> m_buttons;
};

} // namespace mse
