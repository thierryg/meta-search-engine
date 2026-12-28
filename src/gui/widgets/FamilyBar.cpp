#include "gui/widgets/FamilyBar.h"

#include "gui/Downloading.h"
#include "gui/Texts.h"
#include "gui/Theme.h"
#include "gui/widgets/FlowLayout.h"
#include "gui/widgets/SourceTree.h"
#include "gui/widgets/Widgets.h"

#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QStyle>
#include <QWidgetAction>

namespace mse {

FamilyBar::FamilyBar(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    auto* layout = new FlowLayout(8, this);
    const auto chip = [this, layout](const QString& icon, const QString& name) {
        auto* button = new QToolButton;
        button->setProperty("chip", true);
        button->setObjectName(name);
        button->setIcon(Theme::icon(icon));
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setCheckable(true);
        button->setFocusPolicy(Qt::StrongFocus);
        layout->addWidget(button);
        return button;
    };
    m_everywhere = chip(QStringLiteral("search"), QStringLiteral("everywhere"));
    m_everywhere->setText(tr("Everywhere"));
    m_everywhere->setToolTip(tr("Every enabled source."));
    m_everywhere->setChecked(true);
    connect(m_everywhere, &QToolButton::clicked, this, [this] {
        setSelected({});
        emit changed();
    });
    for (const auto group : allGroups()) {
        auto* button = chip(Texts::icon(group), QStringLiteral("family-") + groupId(group));
        button->setPopupMode(QToolButton::MenuButtonPopup);
        button->setMenu(createPicker(group));
        connect(button, &QToolButton::clicked, this, [this, group] { onClicked(group); });
        m_buttons[group] = button;
    }
    refresh();
}

QMenu* FamilyBar::createPicker(SourceGroup group)
{
    auto* menu = new QMenu(this);
    connect(menu, &QMenu::aboutToShow, this, [this, menu, group] {
        if (!menu->isEmpty()) {
            menu->findChild<SourceTree*>()->refresh();
            return;
        }
        auto* panel = new QWidget;
        panel->setObjectName(QStringLiteral("popup"));
        auto* layout = new QVBoxLayout(panel);
        layout->setContentsMargins(12, 12, 12, 12);
        auto* title = new QLabel(Texts::group(group));
        title->setObjectName(QStringLiteral("cardTitle"));
        auto* filter = new QLineEdit;
        filter->setPlaceholderText(tr("Find a source"));
        filter->setClearButtonEnabled(true);
        auto* tree = new SourceTree(m_services);
        tree->setGroup(group);
        tree->setHeaderHidden(true);
        for (int column = SourceTree::Name + 1; column < SourceTree::ColumnCount; ++column) {
            tree->setColumnHidden(column, true);
        }
        tree->setMinimumSize(380, 300);
        connect(filter, &QLineEdit::textChanged, tree, &SourceTree::setFilter);
        connect(tree, &SourceTree::choiceChanged, this, &FamilyBar::refresh);
        auto* actions = new QHBoxLayout;
        actions->addWidget(selectionButtons(tree, [tree](bool all) { tree->setDisplayedEnabled(all); }));
        actions->addStretch();
        actions->addWidget(iconButton(QStringLiteral("settings"), tr("Manage"), this, [this, menu, group] {
            menu->close();
            emit manageRequested(group);
        }));
        layout->addWidget(title);
        layout->addWidget(filter);
        layout->addWidget(tree, 1);
        layout->addLayout(actions);
        auto* action = new QWidgetAction(menu);
        action->setDefaultWidget(panel);
        menu->addAction(action);
        filter->setFocus();
    });
    return menu;
}

QStringList FamilyBar::selected() const
{
    QStringList groups;
    for (const auto group : allGroups()) {
        if (m_buttons[group]->isChecked()) {
            groups.append(groupId(group));
        }
    }
    return groups;
}

void FamilyBar::setSelected(const QStringList& groups)
{
    bool any = false;
    for (const auto group : allGroups()) {
        const bool wanted = groups.contains(groupId(group));
        m_buttons[group]->setChecked(wanted);
        any = any || wanted;
    }
    m_everywhere->setChecked(!any);
}

void FamilyBar::onClicked(SourceGroup group)
{
    auto* button = m_buttons[group];
    if (button->isChecked() && !allowFamily(this, m_services, group)) {
        button->setChecked(false);
    }
    refresh();
    m_everywhere->setChecked(selected().isEmpty());
    if (button->isChecked() && m_services.enabledIn(group) == 0) { // Nothing to search yet: the user chooses.
        button->showMenu();
    }
    emit changed();
}

bool FamilyBar::allowSelected()
{
    for (const auto group : allGroups()) {
        if (m_buttons[group]->isChecked() && !allowFamily(this, m_services, group)) {
            return false;
        }
    }
    refresh();
    return true;
}

void FamilyBar::refresh()
{
    for (const auto group : allGroups()) {
        auto* button = m_buttons[group];
        const bool allowed = m_services.isAllowed(group);
        const int count = m_services.enabledIn(group);
        button->setText(allowed ? QStringLiteral("%1  %2").arg(Texts::family(group)).arg(count) : Texts::family(group));
        button->setToolTip(allowed ? tr("%1. Enabled sources: %2. The arrow shows them.").arg(Texts::group(group)).arg(count)
                                   : tr("%1: not connected. Click to connect.").arg(Texts::group(group)));
        if (button->property("off").toBool() == allowed) {
            button->setProperty("off", !allowed);
            button->style()->unpolish(button);
            button->style()->polish(button);
        }
    }
}

} // namespace mse
