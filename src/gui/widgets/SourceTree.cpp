#include "gui/widgets/SourceTree.h"

#include "gui/Texts.h"
#include "gui/widgets/Widgets.h"

#include <QHeaderView>
#include <QLocale>
#include <QTreeWidgetItemIterator>

namespace mse {
namespace {

constexpr int kFolder = Qt::UserRole + 1; ///< Identifier of a family or of a subject.
constexpr qsizetype kManySources = 25;    ///< Above this number, a family is divided by subjects.

} // namespace

SourceTree::SourceTree(Services& services, QWidget* parent) : QTreeWidget(parent), m_services(services)
{
    setObjectName(QStringLiteral("sources"));
    setHeaderLabels({tr("Name"), tr("Results"), tr("Rights"), tr("Account"), tr("Verified"), tr("State")});
    setUniformRowHeights(true);
    header()->setStretchLastSection(false);
    header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    header()->setSectionResizeMode(Name, QHeaderView::Stretch);
    connect(this, &QTreeWidget::itemChanged, this, &SourceTree::onItemChanged);
}

void SourceTree::setGroup(std::optional<SourceGroup> group)
{
    m_group = group;
    refresh();
}

void SourceTree::setFilter(const QString& text)
{
    m_text = text.trimmed();
    applyFilter();
}

void SourceTree::setOnlyEnabled(bool only)
{
    m_onlyEnabled = only;
    applyFilter();
}

void SourceTree::refresh()
{
    m_updating = true;
    QStringList open;
    for (QTreeWidgetItemIterator it(this); *it; ++it) {
        if ((*it)->isExpanded()) {
            open.append((*it)->data(0, kFolder).toString());
        }
    }
    const QString current = selected() ? selected()->id : QString();
    clear();
    const auto folder = [](QTreeWidgetItem* item, const QString& id) {
        item->setData(0, kFolder, id);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        return item;
    };
    for (const auto group : allGroups()) {
        if (m_group && *m_group != group) {
            continue;
        }
        QList<Source> sources;
        for (const auto& source : m_services.sources().sources()) {
            if (source.group == group) {
                sources.append(source);
            }
        }
        // A single family needs no folder with its own name.
        auto* parent = m_group ? invisibleRootItem() : folder(new QTreeWidgetItem(this), groupId(group));
        QMap<qsizetype, QTreeWidgetItem*> subjects;
        const bool divided = sources.size() > kManySources;
        for (const auto& source : std::as_const(sources)) {
            if (divided && !source.topic.isEmpty()) {
                subjects[allTopics().indexOf(source.topic)] = nullptr;
            }
        }
        for (auto it = subjects.begin(); it != subjects.end(); ++it) {
            it.value() = folder(new QTreeWidgetItem(parent), groupId(group) + u'/' + allTopics()[it.key()]);
        }
        for (const auto& source : std::as_const(sources)) {
            const QString date = source.verified.isValid() ? QLocale().toString(source.verified, QLocale::ShortFormat) : QString();
            auto* item = new QTreeWidgetItem(subjects.value(allTopics().indexOf(source.topic), parent),
                                             {source.name, Texts::method(source.kind), Texts::rights(source.rights), source.auth.isEmpty() ? QString() : tr("Needed"), date});
            item->setData(0, Qt::UserRole, source.id);
            item->setToolTip(0, (source.description + u'\n' + source.url).trimmed().toHtmlEscaped());
            item->setCheckState(0, source.enabled ? Qt::Checked : Qt::Unchecked);
            if (source.id == current) {
                setCurrentItem(item);
            }
        }
        for (auto it = subjects.cbegin(); it != subjects.cend(); ++it) {
            it.value()->setText(0, QStringLiteral("%1 (%2)").arg(Texts::topic(allTopics()[it.key()])).arg(it.value()->childCount()));
            it.value()->setExpanded(open.contains(it.value()->data(0, kFolder).toString()));
        }
        if (!m_group) {
            parent->setText(0, QStringLiteral("%1 (%2)").arg(Texts::group(group)).arg(sources.size()));
            parent->setExpanded(open.contains(groupId(group)));
        }
    }
    m_updating = false;
    updateStates();
    applyFilter();
}

void SourceTree::updateStates()
{
    m_updating = true;
    QHash<QString, const Source*> known; // The list has thousands of lines.
    for (const auto& source : m_services.sources().sources()) {
        known.insert(source.id, &source);
    }
    for (QTreeWidgetItemIterator it(this, QTreeWidgetItemIterator::NoChildren); *it; ++it) {
        const Source* source = known.value((*it)->data(0, Qt::UserRole).toString());
        if (!source) {
            continue;
        }
        const auto record = m_services.watcher().record(source->host().toLower());
        const auto [text, color] = Texts::watch(record);
        if (record.state != WatchState::Unknown) {
            (*it)->setText(State, text);
            (*it)->setForeground(State, color);
            (*it)->setToolTip(State, Texts::watchDetails(record));
        }
    }
    m_updating = false;
}

void SourceTree::applyFilter()
{
    const bool searching = !m_text.isEmpty() || m_onlyEnabled;
    // The name of a subject displays all its sources.
    const auto filter = [&](const auto& self, QTreeWidgetItem* item, bool wanted) -> bool {
        const bool isFolder = !item->data(0, kFolder).isNull();
        wanted = wanted || m_text.isEmpty() || item->text(0).contains(m_text, Qt::CaseInsensitive);
        bool visible = !isFolder && wanted && (!m_onlyEnabled || item->checkState(0) == Qt::Checked);
        for (int i = 0; i < item->childCount(); ++i) {
            visible |= self(self, item->child(i), wanted);
        }
        item->setHidden(!visible);
        if (isFolder && searching) {
            item->setExpanded(true);
        }
        return visible;
    };
    for (int i = 0; i < topLevelItemCount(); ++i) {
        filter(filter, topLevelItem(i), false);
    }
}

const Source* SourceTree::selected() const
{
    const auto* item = currentItem();
    return item ? m_services.sources().find(item->data(0, Qt::UserRole).toString()) : nullptr;
}

void SourceTree::onItemChanged(QTreeWidgetItem* item)
{
    const QString id = item->data(0, Qt::UserRole).toString();
    if (m_updating || id.isEmpty()) { // A folder changes its children, which arrive here one by one.
        return;
    }
    const Source* source = m_services.sources().find(id);
    const bool enabled = item->checkState(0) == Qt::Checked;
    if (source && source->enabled != enabled) {
        save({id}, enabled);
    }
}

void SourceTree::setDisplayedEnabled(bool enabled)
{
    QStringList ids;
    m_updating = true; // One write for the whole list, not one for each source.
    for (QTreeWidgetItemIterator it(this, QTreeWidgetItemIterator::NoChildren); *it; ++it) {
        if (!(*it)->isHidden() && ((*it)->checkState(0) == Qt::Checked) != enabled) {
            (*it)->setCheckState(0, enabled ? Qt::Checked : Qt::Unchecked);
            ids.append((*it)->data(0, Qt::UserRole).toString());
        }
    }
    m_updating = false;
    if (!ids.isEmpty()) {
        save(ids, enabled);
    }
}

void SourceTree::save(const QStringList& ids, bool enabled)
{
    if (const auto saved = m_services.sources().setEnabled(ids, enabled); !saved) {
        showError(this, Texts::error(saved.error()));
    }
    emit choiceChanged();
}

} // namespace mse
