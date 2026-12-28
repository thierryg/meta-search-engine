/// @file SourceTree.h
#pragma once

#include "core/Services.h"

#include <QTreeWidget>

#include <optional>

namespace mse {

/// Sources with their check boxes, gathered by family and by subject. The choices are saved at
/// once. Used by the page Sources and by the short lists of the page Search.
class SourceTree final : public QTreeWidget
{
    Q_OBJECT

public:
    enum Column { Name, Method, Rights, Account, Verified, State, ColumnCount };

    explicit SourceTree(Services& services, QWidget* parent = nullptr);

    /// Shows one family, or every family without an argument.
    void setGroup(std::optional<SourceGroup> group);
    /// Shows the sources whose name, or the name of their subject, contains the text.
    void setFilter(const QString& text);
    void setOnlyEnabled(bool only);
    void refresh();
    /// Shows the last outcomes of the watcher, without any other change.
    void updateStates();
    /// Enables or disables every displayed source.
    void setDisplayedEnabled(bool enabled);
    [[nodiscard]] const Source* selected() const;

signals:
    /// Some sources were enabled or disabled.
    void choiceChanged();

private:
    void applyFilter();
    void onItemChanged(QTreeWidgetItem* item);
    void save(const QStringList& ids, bool enabled);

    Services& m_services;
    std::optional<SourceGroup> m_group;
    QString m_text;
    bool m_onlyEnabled{false};
    bool m_updating{false};
};

} // namespace mse
