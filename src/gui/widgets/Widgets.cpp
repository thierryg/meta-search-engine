#include "gui/widgets/Widgets.h"

#include "gui/Theme.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>

namespace mse {

QLabel* textLabel(const QString& text)
{
    auto* label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

QLabel* mutedLabel(const QString& text)
{
    auto* label = textLabel(text);
    label->setObjectName(QStringLiteral("muted"));
    return label;
}

QLabel* titleLabel(const QString& text)
{
    auto* label = new QLabel(text);
    label->setObjectName(QStringLiteral("pageTitle"));
    return label;
}

QPushButton* iconButton(const QString& icon, const QString& text, QWidget* context, std::function<void()> action)
{
    auto* button = new QPushButton(Theme::icon(icon), text);
    QObject::connect(button, &QPushButton::clicked, context, std::move(action));
    return button;
}

QTreeWidget* columnList(const QStringList& headers)
{
    auto* tree = new QTreeWidget;
    tree->setHeaderLabels(headers);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    return tree;
}

QTreeWidgetItem* addRow(QTreeWidget* tree, const QStringList& texts, const QVariant& data)
{
    auto* item = new QTreeWidgetItem(tree, texts);
    item->setData(0, Qt::UserRole, data);
    item->setToolTip(0, texts.value(0));
    return item;
}

QWidget* selectionButtons(QAbstractItemView* list, std::function<void(bool)> select)
{
    if (!select) {
        list->setSelectionMode(QAbstractItemView::ExtendedSelection);
        select = [list](bool all) {
            all ? list->selectAll() : list->clearSelection();
            list->setFocus();
        };
    }
    auto* box = new QWidget;
    auto* layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* all = new QPushButton(QCoreApplication::translate("Widgets", "Select all"));
    all->setObjectName(QStringLiteral("selectAll"));
    auto* none = new QPushButton(QCoreApplication::translate("Widgets", "Deselect all"));
    none->setObjectName(QStringLiteral("deselectAll"));
    QObject::connect(all, &QPushButton::clicked, list, [select] { select(true); });
    QObject::connect(none, &QPushButton::clicked, list, [select] { select(false); });
    layout->addWidget(all);
    layout->addWidget(none);
    return box;
}

void checkAll(QTreeWidget* list, bool checked)
{
    {
        const QSignalBlocker blocker(list);
        for (int i = 0; i < list->topLevelItemCount(); ++i) {
            list->topLevelItem(i)->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
        }
    }
    list->viewport()->update();
}

void showError(QWidget* parent, const QString& text)
{
    QMessageBox box(QMessageBox::Warning, QStringLiteral("Meta Search Engine"), text, QMessageBox::Ok, parent);
    box.setTextFormat(Qt::PlainText);
    box.exec();
}

bool confirm(QWidget* parent, const QString& text, const QString& details)
{
    QMessageBox box(QMessageBox::Question, QStringLiteral("Meta Search Engine"), text,
                    QMessageBox::Yes | QMessageBox::Cancel, parent);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(details);
    box.setDefaultButton(QMessageBox::Cancel);
    return box.exec() == QMessageBox::Yes;
}

} // namespace mse
