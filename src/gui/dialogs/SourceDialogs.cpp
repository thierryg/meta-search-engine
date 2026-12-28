#include "gui/dialogs/SourceDialogs.h"

#include "gui/Texts.h"
#include "gui/widgets/Widgets.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUuid>

namespace mse {
namespace {

void select(QComboBox* box, const QVariant& data)
{
    box->setCurrentIndex(std::max(0, box->findData(data)));
}

} // namespace

SourceDialog::SourceDialog(const Source* source, QWidget* parent)
    : QDialog(parent), m_source(source ? *source : Source{}), m_isNew(!source)
{
    setWindowTitle(source ? tr("Edit %1").arg(source->name) : tr("New source"));
    resize(640, 620);
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    m_name = new QLineEdit(m_source.name);
    m_name->setObjectName(QStringLiteral("name"));
    m_url = new QLineEdit(m_source.url);
    m_url->setObjectName(QStringLiteral("url"));
    m_url->setPlaceholderText(QStringLiteral("https://example.org/search?q={query}"));
    m_description = new QLineEdit(m_source.description);
    m_group = new QComboBox;
    for (const auto group : allGroups()) {
        m_group->addItem(Texts::group(group), int(group));
    }
    select(m_group, int(m_source.group));
    m_kind = new QComboBox;
    m_kind->addItem(tr("Link to its search page"), int(SourceKind::Link));
    m_kind->addItem(QStringLiteral("RSS, Atom, OPDS, Torznab"), int(SourceKind::Feed));
    m_kind->addItem(QStringLiteral("JSON"), int(SourceKind::Json));
    m_kind->addItem(QStringLiteral("HTML"), int(SourceKind::Html));
    select(m_kind, int(m_source.kind));
    m_auth = new QComboBox;
    m_auth->addItem(tr("No account"), QString());
    m_auth->addItem(tr("User name and password"), QStringLiteral("basic"));
    m_auth->addItem(tr("User name and password, on the login page of the site"), QStringLiteral("form"));
    m_auth->addItem(tr("Key in the address, as {key}"), QStringLiteral("key"));
    m_auth->addItem(tr("Key in the Authorization header"), QStringLiteral("bearer"));
    select(m_auth, m_source.auth);
    m_rights = new QComboBox;
    for (const char* id : {"open", "mixed", "unverified"}) {
        m_rights->addItem(Texts::rights(QString::fromLatin1(id)), QString::fromLatin1(id));
    }
    select(m_rights, m_source.rights.isEmpty() ? QStringLiteral("unverified") : m_source.rights);
    auto* categories = new QHBoxLayout;
    for (const auto category : allCategories()) {
        auto* box = new QCheckBox(Texts::category(category));
        box->setChecked(m_source.categories.testFlag(category));
        m_categories.append(box);
        categories->addWidget(box);
    }
    categories->addStretch();
    m_priority = new QSpinBox;
    m_priority->setRange(1, 100);
    m_priority->setValue(m_source.priority);
    m_timeout = new QSpinBox;
    m_timeout->setRange(1, 180);
    m_timeout->setValue(m_source.timeout);
    m_timeout->setSuffix(QStringLiteral(" s"));
    m_local = new QCheckBox(tr("This service is on my computer or on my local network"));
    m_local->setChecked(m_source.isLocal());
    m_options = new QPlainTextEdit;
    m_options->setObjectName(QStringLiteral("options"));
    QJsonObject options = m_source.options;
    options.remove(QStringLiteral("local"));
    m_options->setPlainText(options.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(options).toJson()));
    m_options->setPlaceholderText(QStringLiteral("{\"items\": \"results\", \"fields\": {\"title\": \"title\", \"url\": \"url\"}}"));
    form->addRow(tr("Name"), m_name);
    form->addRow(tr("Address"), m_url);
    form->addRow(tr("Description"), m_description);
    form->addRow(tr("Family"), m_group);
    form->addRow(tr("Method"), m_kind);
    form->addRow(tr("Content"), categories);
    form->addRow(tr("Account"), m_auth);
    form->addRow(tr("Rights"), m_rights);
    form->addRow(tr("Priority"), m_priority);
    form->addRow(tr("Time limit"), m_timeout);
    form->addRow(QString(), m_local);
    form->addRow(tr("Reading rules (JSON)"), m_options);
    layout->addLayout(form, 1);
    m_problem = textLabel();
    m_problem->setObjectName(QStringLiteral("errorText"));
    layout->addWidget(m_problem);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &SourceDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

Source SourceDialog::source() const
{
    Source source = m_source;
    source.origin = SourceOrigin::User;
    source.name = m_name->text().trimmed();
    if (m_isNew) {
        static const QRegularExpression others(QStringLiteral("[^a-z0-9]+"));
        const QString slug = source.name.toLower().replace(others, QStringLiteral("-")).left(40);
        source.id = QStringLiteral("user-") + slug + u'-' + QUuid::createUuid().toString(QUuid::Id128).left(6);
    }
    source.url = m_url->text().trimmed();
    source.description = m_description->text().trimmed();
    source.group = static_cast<SourceGroup>(m_group->currentData().toInt());
    source.kind = static_cast<SourceKind>(m_kind->currentData().toInt());
    source.auth = m_auth->currentData().toString();
    source.rights = m_rights->currentData().toString();
    for (int i = 0; i < m_categories.size(); ++i) {
        source.categories.setFlag(allCategories()[i], m_categories[i]->isChecked());
    }
    source.priority = m_priority->value();
    source.timeout = m_timeout->value();
    source.options = QJsonDocument::fromJson(m_options->toPlainText().toUtf8()).object();
    if (m_local->isChecked()) {
        source.options[QStringLiteral("local")] = true;
    }
    return source;
}

void SourceDialog::accept()
{
    QJsonParseError error;
    const QByteArray options = m_options->toPlainText().trimmed().toUtf8();
    if (!options.isEmpty() && !QJsonDocument::fromJson(options, &error).isObject()) {
        m_problem->setText(tr("The reading rules are not valid JSON: %1").arg(error.errorString()));
        return;
    }
    if (const auto valid = validateSource(source()); !valid) {
        m_problem->setText(Texts::error(valid.error()));
        return;
    }
    QDialog::accept();
}

AccountDialog::AccountDialog(const QString& name, bool withUser, const Credentials& current, bool persistent, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Account of %1").arg(name));
    setMinimumWidth(420);
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    m_user = new QLineEdit(current.user);
    m_user->setObjectName(QStringLiteral("user"));
    m_password = new QLineEdit(current.password);
    m_password->setObjectName(QStringLiteral("password"));
    m_password->setEchoMode(QLineEdit::Password);
    if (withUser) {
        form->addRow(tr("User name"), m_user);
    } else {
        m_user->setParent(this);
        m_user->hide();
    }
    form->addRow(withUser ? tr("Password") : tr("Key"), m_password);
    layout->addLayout(form);
    layout->addWidget(mutedLabel(persistent ? tr("Stored in the password manager of the desktop. Leave both fields empty to delete it.")
                                            : tr("No password manager is available: it will be forgotten when the program closes.")));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

Credentials AccountDialog::credentials() const
{
    return {m_user->text(), m_password->text()};
}

} // namespace mse
