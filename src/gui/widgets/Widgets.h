/// @file Widgets.h
/// Small building blocks shared by the pages.
#pragma once

#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <functional>

namespace mse {

/// Address of the project, displayed by the About window.
inline constexpr char kProjectUrl[] = "https://github.com/thierryg/meta-search-engine";

/// Selectable text that wraps. External text is never interpreted as HTML.
[[nodiscard]] QLabel* textLabel(const QString& text = {});
[[nodiscard]] QLabel* mutedLabel(const QString& text = {});
[[nodiscard]] QLabel* titleLabel(const QString& text);
[[nodiscard]] QPushButton* iconButton(const QString& icon, const QString& text, QWidget* context,
                                      std::function<void()> action);
/// Flat list with columns; the first one takes the available width.
[[nodiscard]] QTreeWidget* columnList(const QStringList& headers);
/// Row whose cells contain the given texts.
QTreeWidgetItem* addRow(QTreeWidget* tree, const QStringList& texts, const QVariant& data = {});
/// Buttons "Select all" and "Deselect all" of a list. Without `select`, they select the rows. A
/// list with check boxes gives a function that changes them.
[[nodiscard]] QWidget* selectionButtons(QAbstractItemView* list, std::function<void(bool)> select = {});
/// Ticks or clears the boxes of a flat list, without one signal for each row.
void checkAll(QTreeWidget* list, bool checked);
void showError(QWidget* parent, const QString& text);
[[nodiscard]] bool confirm(QWidget* parent, const QString& text, const QString& details = {});

} // namespace mse
