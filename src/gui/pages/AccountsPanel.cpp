#include "gui/pages/AccountsPanel.h"

#include "gui/Async.h"
#include "gui/Texts.h"
#include "gui/dialogs/SourceDialogs.h"
#include "gui/widgets/FlowLayout.h"
#include "gui/widgets/Widgets.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QRegularExpression>
#include <QUuid>

namespace mse {

SiteDialog::SiteDialog(bool persistent, QWidget* parent)
    : QDialog(parent), m_id(QStringLiteral("user-") + QUuid::createUuid().toString(QUuid::Id128).left(12))
{
    setWindowTitle(tr("New site"));
    setMinimumWidth(560);
    auto* layout = new QVBoxLayout(this);
    m_form = new QFormLayout;
    m_name = new QLineEdit;
    m_name->setObjectName(QStringLiteral("siteName"));
    m_url = new QLineEdit;
    m_url->setObjectName(QStringLiteral("siteUrl"));
    m_url->setPlaceholderText(QStringLiteral("https://example.org/search?q={query}"));
    m_access = new QComboBox;
    m_access->setObjectName(QStringLiteral("siteAccess"));
    m_access->addItem(tr("Login page of the site"), QStringLiteral("form"));
    m_access->addItem(tr("Window of the browser (HTTP authentication)"), QStringLiteral("basic"));
    m_access->addItem(tr("Key of a Torznab server or of an RSS feed"), QStringLiteral("key"));
    m_page = new QLineEdit;
    m_page->setObjectName(QStringLiteral("sitePage"));
    m_page->setPlaceholderText(QStringLiteral("https://example.org/login"));
    m_user = new QLineEdit;
    m_user->setObjectName(QStringLiteral("siteUser"));
    m_password = new QLineEdit;
    m_password->setObjectName(QStringLiteral("sitePassword"));
    m_password->setEchoMode(QLineEdit::Password);
    m_form->addRow(tr("Name"), m_name);
    m_form->addRow(tr("Address of a search"), m_url);
    m_form->addRow(QString(), mutedLabel(tr("Search a word on the site, copy the address of the page, then replace the word by {query}.")));
    m_form->addRow(tr("Access"), m_access);
    m_form->addRow(tr("Login page"), m_page);
    m_form->addRow(tr("User name"), m_user);
    m_form->addRow(tr("Password or key"), m_password);
    layout->addLayout(m_form);
    layout->addWidget(mutedLabel(persistent ? tr("The password is stored in the password manager of the desktop, and is only sent to this site.")
                                            : tr("No password manager is available: it will be forgotten when the program closes.")));
    m_problem = textLabel();
    m_problem->setObjectName(QStringLiteral("errorText"));
    layout->addWidget(m_problem);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &SiteDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_access, &QComboBox::currentIndexChanged, this, &SiteDialog::updateFields);
    layout->addWidget(buttons);
    updateFields();
}

void SiteDialog::updateFields()
{
    const QString access = m_access->currentData().toString();
    m_page->setEnabled(access == QLatin1String("form"));
    m_user->setEnabled(access != QLatin1String("key"));
    m_url->setPlaceholderText(access == QLatin1String("key") ? QStringLiteral("https://example.org/api?t=search&apikey={key}&q={query}")
                                                             : QStringLiteral("https://example.org/search?q={query}"));
}

Source SiteDialog::source() const
{
    Source source;
    source.id = m_id;
    source.name = m_name->text().trimmed();
    source.url = m_url->text().trimmed();
    source.origin = SourceOrigin::User;
    source.group = SourceGroup::Torrent;
    source.auth = m_access->currentData().toString();
    source.kind = source.auth == QLatin1String("key") ? SourceKind::Feed : SourceKind::Html;
    source.rights = QStringLiteral("unverified");
    source.enabled = true;
    const QUrl address(source.url.section(u'{', 0, 0));
    if (address.host() == QLatin1String("localhost") || address.host() == QLatin1String("127.0.0.1")) {
        source.options[QStringLiteral("local")] = true;
    }
    if (const QString page = m_page->text().trimmed(); m_page->isEnabled() && !page.isEmpty()) {
        source.options[QStringLiteral("login")] = QJsonObject{{QStringLiteral("page"), page}};
    }
    return source;
}

Credentials SiteDialog::credentials() const
{
    return {m_user->isEnabled() ? m_user->text() : QString(), m_password->text()};
}

void SiteDialog::accept()
{
    const Source site = source();
    if (const auto valid = validateSource(site); !valid) {
        m_problem->setText(Texts::error(valid.error()));
    } else if (!site.url.contains(QLatin1String("{query}"))) {
        m_problem->setText(tr("The address must contain {query}, which is replaced by the words of the search."));
    } else {
        QDialog::accept();
    }
}

AccountsPanel::AccountsPanel(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(mutedLabel(tr("One user name and one password for each site. The program signs in by itself before the search, and "
                                    "uses the same account to download the torrents.")));
    m_list = columnList({tr("Site"), tr("Address"), tr("User name"), tr("State")});
    m_list->setObjectName(QStringLiteral("accounts"));
    m_list->setMinimumHeight(260);
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, &AccountsPanel::updateButtons);
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, &AccountsPanel::editAccount);
    layout->addWidget(m_list, 1);
    auto* row = new QHBoxLayout;
    auto* actions = new FlowLayout(8); // On two lines in a small window.
    row->addLayout(actions, 1);
    actions->addWidget(iconButton(QStringLiteral("add"), tr("Add a site"), this, [this] { addSite(); }));
    m_edit = iconButton(QStringLiteral("key"), tr("Account"), this, [this] { editAccount(); });
    m_test = iconButton(QStringLiteral("domain"), tr("Test"), this, [this] { testAccount(); });
    m_forget = iconButton(QStringLiteral("remove"), tr("Forget the account"), this, [this] { forgetAccount(); });
    for (auto* button : {m_edit, m_test, m_forget}) {
        actions->addWidget(button);
    }
    row->addWidget(selectionButtons(m_list));
    layout->addLayout(row);
    layout->addWidget(mutedLabel(tr("A site that asks for a CAPTCHA or a second factor cannot be used this way: use Jackett or Prowlarr. "
                                    "The page Sources edits or deletes a site.")));
    refresh();
}

void AccountsPanel::showEvent(QShowEvent* event)
{
    refresh(); // The page Sources can have changed the list.
    QWidget::showEvent(event);
}

void AccountsPanel::refresh()
{
    QStringList ids;
    for (const auto& source : selected()) {
        ids.append(source.id);
    }
    m_list->clear();
    for (const auto& source : m_services.sources().sources()) {
        if (source.auth.isEmpty()) {
            continue;
        }
        const auto account = m_services.secrets().read(SecretStore::keyFor(source));
        const bool known = account && !account->isEmpty();
        const QString state = !account ? Texts::error(account.error()) : !known ? tr("No account") : m_states.value(source.id, tr("Stored"));
        auto* item = addRow(m_list, {source.name, source.host(), known ? account->user : QString(), state}, source.id);
        item->setToolTip(3, state);
        item->setSelected(ids.contains(source.id));
    }
    updateButtons();
}

QList<Source> AccountsPanel::selected(bool withAccount) const
{
    QList<Source> sources;
    for (const auto* item : m_list->selectedItems()) {
        const Source* source = m_services.sources().find(item->data(0, Qt::UserRole).toString());
        if (source && (!withAccount || !m_services.secrets().read(SecretStore::keyFor(*source)).value_or(Credentials{}).isEmpty())) {
            sources.append(*source);
        }
    }
    return sources;
}

void AccountsPanel::updateButtons()
{
    const bool known = !selected(true).isEmpty();
    m_edit->setEnabled(m_list->selectedItems().size() == 1);
    m_test->setEnabled(known);
    m_forget->setEnabled(known);
}

void AccountsPanel::addSite()
{
    SiteDialog dialog(m_services.secrets().isPersistent(), this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const Source source = dialog.source();
    auto saved = m_services.sources().save(source);
    if (saved && !dialog.credentials().isEmpty()) {
        saved = m_services.setAccount(source, dialog.credentials());
    }
    if (!saved) {
        showError(this, Texts::error(saved.error()));
    }
    refresh();
}

void AccountsPanel::editAccount()
{
    const auto sources = selected();
    if (sources.size() != 1) {
        return;
    }
    const Source* source = &sources.first();
    auto& secrets = m_services.secrets();
    AccountDialog dialog(source->name, source->hasUserName(), secrets.read(SecretStore::keyFor(*source)).value_or(Credentials{}),
                         secrets.isPersistent(), this);
    if (dialog.exec() == QDialog::Accepted) {
        m_states.remove(source->id);
        if (const auto saved = m_services.setAccount(*source, dialog.credentials()); !saved) {
            showError(this, Texts::error(saved.error()));
        }
        refresh();
    }
}

void AccountsPanel::testAccount()
{
    const auto sources = selected(true);
    for (const auto& source : sources) {
        m_states[source.id] = tr("Testing…");
        runAsync(this, [this, source] { return m_services.checkAccount(source); },
                 [this, id = source.id](const Status& works) {
                     m_states[id] = works ? tr("The account works") : Texts::error(works.error());
                     refresh();
                 });
    }
    refresh();
}

void AccountsPanel::forgetAccount()
{
    const auto sources = selected(true);
    if (sources.isEmpty() || !confirm(this, sources.size() == 1 ? tr("Forget the account of %1?").arg(sources.first().name)
                                                                : tr("Forget the selected accounts? (%1)").arg(sources.size()))) {
        return;
    }
    for (const auto& source : sources) {
        m_states.remove(source.id);
        if (const auto done = m_services.setAccount(source, {}); !done) {
            showError(this, Texts::error(done.error()));
            break; // The next ones would fail for the same reason.
        }
    }
    refresh();
}

} // namespace mse
