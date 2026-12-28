#include "gui/pages/SourcesPage.h"

#include "core/AddressPolicy.h"
#include "core/Files.h"

#include "gui/Async.h"
#include "gui/Downloading.h"
#include "gui/Texts.h"
#include "gui/Theme.h"
#include "gui/dialogs/SourceDialogs.h"
#include "gui/widgets/FlowLayout.h"
#include "gui/widgets/Widgets.h"

#include <QFileDialog>
#include <QLocale>
#include <QMessageBox>

namespace mse {
SourcesPage::SourcesPage(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    setObjectName(QStringLiteral("page"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 14);
    layout->setSpacing(12);
    auto* top = new QHBoxLayout;
    top->addWidget(titleLabel(tr("Sources")), 1);
    m_sync = iconButton(QStringLiteral("refresh"), tr("Synchronize now"), this, [this] { synchronize(); });
    top->addWidget(iconButton(QStringLiteral("add"), tr("Add a source"), this, [this] { edit(true); }));
    top->addWidget(m_sync);
    m_check = iconButton(QStringLiteral("pulse"), tr("Check the sites"), this, [this] { checkSites(); });
    m_check->setObjectName(QStringLiteral("checkSites"));
    m_check->setToolTip(tr("Asks the enabled sites of this family if they still answer. A new address is reported, and never used without your agreement."));
    connect(&services.watcher(), &SourceWatcher::changed, this, &SourcesPage::updateCheck);
    layout->addLayout(top);

    auto* content = new QHBoxLayout;
    content->setSpacing(14);
    m_families = new QListWidget;
    m_families->setObjectName(QStringLiteral("families"));
    m_families->setFixedWidth(236);
    m_families->setIconSize({18, 18});
    m_families->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    content->addWidget(m_families);

    auto* right = new QVBoxLayout;
    right->setSpacing(10);
    auto* card = new QFrame;
    card->setObjectName(QStringLiteral("card"));
    auto* head = new QHBoxLayout(card);
    head->setContentsMargins(16, 12, 16, 12);
    auto* texts = new QVBoxLayout;
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("cardTitle"));
    m_explanation = mutedLabel();
    texts->addWidget(m_title);
    texts->addWidget(m_explanation);
    head->addLayout(texts, 1);
    m_connect = iconButton(QStringLiteral("network"), tr("Connect"), this, [this] { connectFamily(); });
    m_connect->setObjectName(QStringLiteral("connectFamily"));
    m_connect->setProperty("primary", true);
    head->addWidget(m_connect);
    right->addWidget(card);

    auto* tools = new QHBoxLayout;
    m_filter = new QLineEdit;
    m_filter->setObjectName(QStringLiteral("filter"));
    m_filter->setPlaceholderText(tr("Find a source"));
    m_filter->setClearButtonEnabled(true);
    m_onlyEnabled = new QCheckBox(tr("Only the enabled ones"));
    m_onlyEnabled->setObjectName(QStringLiteral("onlyEnabled"));
    m_tree = new SourceTree(services);
    connect(m_filter, &QLineEdit::textChanged, m_tree, &SourceTree::setFilter);
    connect(m_onlyEnabled, &QCheckBox::toggled, m_tree, &SourceTree::setOnlyEnabled);
    auto* all = selectionButtons(m_tree, [this](bool enabled) { m_tree->setDisplayedEnabled(enabled); });
    all->setToolTip(tr("Only changes the sources that the list displays."));
    tools->addWidget(m_filter, 1);
    tools->addWidget(m_onlyEnabled);
    tools->addWidget(all);
    right->addLayout(tools);

    connect(m_tree, &SourceTree::choiceChanged, this, [this] {
        updateStatus();
        emit changed();
    });
    connect(m_tree, &QTreeWidget::currentItemChanged, this, &SourcesPage::updateActions);
    right->addWidget(m_tree, 1);

    auto* row = new QHBoxLayout;
    auto* actions = new FlowLayout(8); // On two lines in a small window.
    row->addLayout(actions, 1);
    m_edit = iconButton(QStringLiteral("edit"), tr("Edit"), this, [this] { edit(false); });
    m_account = iconButton(QStringLiteral("key"), tr("Account"), this, [this] { editAccount(); });
    m_domain = iconButton(QStringLiteral("domain"), tr("Verify the domain"), this, [this] { inspectDomain(); });
    m_domain->setToolTip(tr("Asks the DNS and the registry of the domain, and detects a change of address."));
    m_remove = iconButton(QStringLiteral("remove"), tr("Delete"), this, [this] { removeSelected(); });
    auto* save = iconButton(QStringLiteral("download"), tr("Export"), this, [this] { exportStates(); });
    save->setToolTip(tr("Saves the state of the sites in a file."));
    for (auto* button : {m_check, save, m_edit, m_account, m_domain, m_remove}) {
        actions->addWidget(button);
    }
    right->addLayout(row);
    content->addLayout(right, 1);
    layout->addLayout(content, 1);
    m_status = mutedLabel();
    layout->addWidget(m_status);

    const auto family = [this](const QString& icon, const QVariant& key) {
        auto* item = new QListWidgetItem(Theme::icon(icon), QString(), m_families);
        item->setData(Qt::UserRole, key);
        item->setSizeHint({0, fontMetrics().height() + 18}); // The view ignores the padding of the style.
    };
    family(QStringLiteral("search"), {});
    for (const auto each : allGroups()) {
        family(Texts::icon(each), int(each));
    }
    connect(m_families, &QListWidget::currentRowChanged, this, [this] {
        m_tree->setGroup(group());
        updateFamily();
        updateActions();
    });
    m_families->setCurrentRow(0);
    updateStatus();
}

std::optional<SourceGroup> SourcesPage::group() const
{
    const auto* item = m_families->currentItem();
    const QVariant key = item ? item->data(Qt::UserRole) : QVariant();
    return key.isValid() ? std::optional(static_cast<SourceGroup>(key.toInt())) : std::nullopt;
}

void SourcesPage::showGroup(SourceGroup group)
{
    m_filter->clear();
    m_onlyEnabled->setChecked(false);
    m_families->setCurrentRow(int(allGroups().indexOf(group)) + 1);
}

void SourcesPage::showEvent(QShowEvent* event)
{
    refresh(); // The page Search can have changed the choices.
    QWidget::showEvent(event);
}

void SourcesPage::refresh()
{
    m_tree->refresh();
    updateStatus();
    updateFamily();
    updateActions();
}

void SourcesPage::updateFamily()
{
    const auto chosen = group();
    m_title->setText(chosen ? Texts::group(*chosen) : tr("Every source"));
    m_explanation->setText(chosen ? Texts::explanation(*chosen)
                                  : tr("Tick the sources that take part in the searches. Each family at left explains what it contains."));
    m_connect->setVisible(chosen && !m_services.isAllowed(*chosen));
}

void SourcesPage::connectFamily()
{
    const auto chosen = group();
    if (!chosen || !allowFamily(this, m_services, *chosen)) {
        return;
    }
    if (*chosen == SourceGroup::Emule) {
        emit ed2kRequested();
    } else {
        emit torRequested(); // Connects the agents too.
    }
    updateFamily();
    emit changed();
}

void SourcesPage::updateStatus()
{
    const auto& sources = m_services.sources().sources();
    QHash<int, QPair<int, int>> counts; // Family: number of sources, number of enabled ones.
    for (const auto& source : sources) {
        for (const int family : {-1, int(source.group)}) {
            counts[family].first += 1;
            counts[family].second += source.enabled ? 1 : 0;
        }
    }
    for (int i = 0; i < m_families->count(); ++i) {
        auto* item = m_families->item(i);
        const QVariant key = item->data(Qt::UserRole);
        const auto count = counts.value(key.isValid() ? key.toInt() : -1);
        const QString name = key.isValid() ? Texts::family(static_cast<SourceGroup>(key.toInt())) : tr("Every source");
        item->setText(QStringLiteral("%1  %2/%3").arg(name).arg(count.second).arg(count.first));
        item->setToolTip(item->text());
    }
    m_status->setText(tr("%1 sources, %2 enabled.").arg(sources.size()).arg(counts.value(-1).second));
}

void SourcesPage::updateActions()
{
    const Source* source = m_tree->selected();
    const bool remote = source && !source->host().isEmpty();
    m_edit->setEnabled(remote && source->kind != SourceKind::Agent); // The settings edit the agents.
    m_account->setEnabled(source && !source->auth.isEmpty());
    m_domain->setEnabled(remote && !source->isLocal() && !isHiddenHost(source->host()) && source->kind != SourceKind::Capsule);
    m_remove->setEnabled(source && source->origin == SourceOrigin::User);
}

void SourcesPage::edit(bool create)
{
    const Source* source = create ? nullptr : m_tree->selected();
    if (!create && !source) {
        return;
    }
    SourceDialog dialog(source, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (const auto saved = m_services.sources().save(dialog.source()); !saved) {
        showError(this, Texts::error(saved.error()));
    }
    refresh();
}

void SourcesPage::editAccount()
{
    const Source* source = m_tree->selected();
    if (!source) {
        return;
    }
    auto& secrets = m_services.secrets();
    AccountDialog dialog(source->name, source->hasUserName(), secrets.read(SecretStore::keyFor(*source)).value_or(Credentials{}),
                         secrets.isPersistent(), this);
    if (dialog.exec() == QDialog::Accepted) {
        if (const auto saved = m_services.setAccount(*source, dialog.credentials()); !saved) {
            showError(this, Texts::error(saved.error()));
        }
    }
}

void SourcesPage::removeSelected()
{
    const Source* source = m_tree->selected();
    if (!source || !confirm(this, tr("Delete %1?").arg(source->name))) {
        return;
    }
    const QString id = source->id;
    if (const auto removed = m_services.sources().remove(id); !removed) {
        showError(this, Texts::error(removed.error()));
    }
    refresh();
}

void SourcesPage::inspectDomain()
{
    const Source* source = m_tree->selected();
    if (!source) {
        return;
    }
    const Source copy = *source;
    m_domain->setEnabled(false);
    m_status->setText(tr("Verifying %1…").arg(copy.host()));
    const QUrl site(QStringLiteral("https://") + copy.host());
    runAsync(this, [this, site] { return m_services.inspectDomain(site); },
             [this, copy](const Result<DomainReport>& report) {
                 updateActions();
                 m_status->clear();
                 if (!report) {
                     showError(this, Texts::error(report.error()));
                     return;
                 }
                 const auto date = [](const QDateTime& value) {
                     return value.isValid() ? QLocale().toString(value.date(), QLocale::ShortFormat) : QStringLiteral("—");
                 };
                 QStringList lines{tr("Addresses: %1").arg(report->addresses.isEmpty() ? tr("none") : report->addresses.join(QLatin1String(", ")))};
                 if (report->registryError.isEmpty()) {
                     lines += {tr("Registrar: %1").arg(report->registrar), tr("Status: %1").arg(report->statuses.join(QLatin1String(", "))),
                               tr("Name servers: %1").arg(report->nameServers.join(QLatin1String(", "))),
                               tr("Registered on %1, expires on %2").arg(date(report->registered), date(report->expires))};
                 } else {
                     lines += tr("Registry: %1").arg(report->registryError);
                 }
                 lines += report->httpStatus ? tr("The website answers (HTTP %1).").arg(report->httpStatus)
                                             : tr("The website does not answer: %1").arg(report->siteError);
                 const QString text = lines.join(u'\n');
                 if (report->movedTo.isEmpty()) {
                     QMessageBox box(QMessageBox::Information, report->domain, text, QMessageBox::Ok, this);
                     box.setTextFormat(Qt::PlainText);
                     box.exec();
                     return;
                 }
                 const QString host = report->movedTo.host();
                 if (!confirm(this, tr("The website redirects to %1. Use this address for %2?").arg(host, copy.name), text)) {
                     return;
                 }
                 Source moved = copy;
                 moved.url.replace(u'/' + copy.host(), u'/' + host);
                 if (const auto saved = m_services.sources().save(moved); !saved) {
                     showError(this, Texts::error(saved.error()));
                 }
                 refresh();
             });
}

void SourcesPage::checkSites()
{
    auto targets = m_services.watchedSites(true, group());
    if (const Source* source = m_tree->selected(); source && !source->enabled) {
        const QString host = source->host().toLower();
        for (const auto& target : m_services.watchedSites(false, source->group)) {
            if (target.id == host) {
                targets.append(target);
            }
        }
    }
    if (targets.isEmpty()) {
        m_status->setText(tr("Enable a source first, or select one."));
        return;
    }
    m_services.watcher().check(targets);
}

void SourcesPage::updateCheck()
{
    auto& watcher = m_services.watcher();
    m_check->setEnabled(!watcher.isRunning());
    if (watcher.isRunning()) {
        m_status->setText(tr("%1 sites to check…").arg(watcher.remaining()));
        return;
    }
    m_tree->updateStates();
    updateStatus();
}

void SourcesPage::exportStates()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Export"), QStringLiteral("sites.csv"), QStringLiteral("CSV (*.csv);;JSON (*.json);;YAML (*.yaml)"));
    if (path.isEmpty()) {
        return;
    }
    const QString format = QFileInfo(path).suffix().toLower();
    const auto targets = m_services.watchedSites(false, group()) + (group() ? QList<WatchTarget>() : m_services.watchedServerLists(false));
    if (const auto saved = writeFile(path, m_services.watcher().report(targets, format == QLatin1String("yml") ? QStringLiteral("yaml") : format)); !saved) {
        showError(this, Texts::error(saved.error()));
    }
}

void SourcesPage::synchronize()
{
    m_sync->setEnabled(false);
    m_status->setText(tr("Synchronizing…"));
    struct Outcome
    {
        QList<Services::DownloadedCatalog> catalogs;
        QString servers;
    };
    runAsync(this,
             [this] {
                 Outcome outcome{m_services.downloadCatalogs(), {}};
                 const Settings settings = m_services.settings();
                 if (settings.syncServers && settings.ed2kEnabled) {
                     const auto report = ServerListSync(m_services.http()).download(settings.serverLists);
                     const auto added = m_services.downloads().ed2k().addServers(report.servers);
                     outcome.servers = added ? QStringLiteral("+%1").arg(*added) : added.error().message;
                 }
                 return outcome;
             },
             [this](const Outcome& outcome) {
                 QStringList lines = m_services.storeCatalogs(outcome.catalogs);
                 if (!outcome.servers.isEmpty()) {
                     lines.append(QStringLiteral("eD2k: ") + outcome.servers);
                 }
                 refresh();
                 m_sync->setEnabled(true);
                 m_status->setText(m_status->text() + u'\n' + lines.join(u'\n'));
             });
}

} // namespace mse
