#include "gui/pages/AgentsPanel.h"

#include "gui/Downloading.h"
#include "gui/Texts.h"
#include "gui/Theme.h"
#include "gui/widgets/FlowLayout.h"
#include "gui/widgets/Widgets.h"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QUuid>

namespace mse {
namespace {

QString protocolName(const QString& id)
{
    static const QHash<QString, QString> names{
        {QStringLiteral("mcp"), QStringLiteral("MCP")},           {QStringLiteral("claude"), QStringLiteral("Anthropic Messages")},
        {QStringLiteral("responses"), QStringLiteral("OpenAI Responses")}, {QStringLiteral("gemini"), QStringLiteral("Gemini Interactions")},
        {QStringLiteral("mistral"), QStringLiteral("Mistral Conversations")}, {QStringLiteral("perplexity"), QStringLiteral("Perplexity Search")},
        {QStringLiteral("chat"), QStringLiteral("Chat Completions")}};
    return names.value(id, id);
}

} // namespace

AgentDialog::AgentDialog(const Source* agent, const QString& key, const QStringList& models, bool persistent, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(agent ? agent->name : tr("New agent"));
    setMinimumWidth(560);
    if (agent) {
        m_agent = *agent;
    } else {
        m_agent.id = QStringLiteral("user-") + QUuid::createUuid().toString(QUuid::Id128).left(12);
        m_agent.kind = SourceKind::Agent;
        m_agent.group = SourceGroup::Ai;
        m_agent.rights = QStringLiteral("mixed");
        m_agent.timeout = 120;
        m_agent.origin = SourceOrigin::User;
    }
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    m_name = new QLineEdit(m_agent.name);
    m_name->setObjectName(QStringLiteral("agentName"));
    m_protocol = new QComboBox;
    m_protocol->setObjectName(QStringLiteral("agentProtocol"));
    for (const char* id : {"mcp", "chat", "responses", "claude", "gemini", "mistral", "perplexity"}) {
        m_protocol->addItem(protocolName(QLatin1String(id)), QLatin1String(id));
    }
    m_protocol->setCurrentIndex(std::max(0, m_protocol->findData(m_agent.options[QStringLiteral("protocol")].toString())));
    m_url = new QLineEdit(m_agent.url);
    m_url->setObjectName(QStringLiteral("agentUrl"));
    m_url->setPlaceholderText(QStringLiteral("https://example.org/mcp"));
    m_model = new QComboBox;
    m_model->setObjectName(QStringLiteral("agentModel"));
    m_model->setEditable(true);
    m_model->addItems(models);
    m_model->setCurrentText(modelOf(m_agent));
    m_key = new QLineEdit(key);
    m_key->setObjectName(QStringLiteral("agentKey"));
    m_key->setEchoMode(QLineEdit::Password);
    form->addRow(tr("Name"), m_name);
    form->addRow(tr("Protocol"), m_protocol);
    form->addRow(tr("Address"), m_url);
    form->addRow(tr("Model"), m_model);
    form->addRow(tr("Key"), m_key);
    layout->addLayout(form);
    const bool known = m_agent.origin != SourceOrigin::User; // The key belongs to the address of the catalog.
    for (QWidget* widget : std::initializer_list<QWidget*>{m_name, m_protocol, m_url}) {
        widget->setEnabled(!known);
    }
    layout->addWidget(mutedLabel(persistent ? tr("The key is stored in the password manager of the desktop, and is only sent to this address.")
                                            : tr("No password manager is available: the key will be forgotten when the program closes.")));
    m_problem = textLabel();
    m_problem->setObjectName(QStringLiteral("errorText"));
    layout->addWidget(m_problem);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &AgentDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_protocol, &QComboBox::currentIndexChanged, this, &AgentDialog::updateFields);
    layout->addWidget(buttons);
    updateFields();
}

void AgentDialog::updateFields()
{
    const QString protocol = m_protocol->currentData().toString();
    m_model->setEnabled(protocol != QLatin1String("mcp") && protocol != QLatin1String("perplexity"));
    // A catalog agent without a key does not expect one.
    m_key->setEnabled(m_agent.origin == SourceOrigin::User || !m_agent.auth.isEmpty());
}

Source AgentDialog::agent() const
{
    Source agent = m_agent;
    agent.name = m_name->text().trimmed();
    agent.url = m_url->text().trimmed();
    agent.options[QStringLiteral("protocol")] = m_protocol->currentData().toString();
    if (m_model->isEnabled()) {
        agent.options[QStringLiteral("model")] = m_model->currentText().trimmed();
    }
    if (agent.origin == SourceOrigin::User) {
        const QString host = QUrl(agent.url).host();
        agent.options[QStringLiteral("local")] = host == QLatin1String("localhost") || host == QLatin1String("127.0.0.1");
        agent.auth = key().isEmpty() ? QString() : QStringLiteral("bearer");
    }
    return agent;
}

void AgentDialog::accept()
{
    const Source value = agent();
    if (const auto valid = validateSource(value); !valid) {
        m_problem->setText(Texts::error(valid.error()));
    } else if (m_model->isEnabled() && modelOf(value).isEmpty()) {
        m_problem->setText(tr("The name of a model is needed."));
    } else {
        QDialog::accept();
    }
}

AgentsPanel::AgentsPanel(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(mutedLabel(tr("The ticked agents search the web with the other sources. Several agents answer the same search in parallel, and "
                                    "a result that many of them found comes first.")));
    m_list = columnList({tr("Agent"), tr("Connection"), tr("Key"), tr("Model"), tr("Questions this month")});
    m_list->setObjectName(QStringLiteral("agents"));
    m_list->setMinimumHeight(330);
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, &AgentsPanel::updateButtons);
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, [this] { edit(false); });
    connect(m_list, &QTreeWidget::itemChanged, this, [this](const QTreeWidgetItem* item, int column) {
        if (!m_filling && column == 0) {
            setEnabled({item->data(0, Qt::UserRole).toString()}, item->checkState(0) == Qt::Checked);
        }
    });
    layout->addWidget(m_list, 1);
    auto* actions = new FlowLayout(8);
    m_edit = iconButton(QStringLiteral("key"), tr("Key and model"), this, [this] { edit(false); });
    m_check = iconButton(QStringLiteral("domain"), tr("Test"), this, [this] { check(); });
    m_page = iconButton(QStringLiteral("open"), tr("Get a key"), this, [this] {
        for (const auto& agent : selected()) {
            QDesktopServices::openUrl(QUrl(agent.options[QStringLiteral("keyPage")].toString()));
        }
    });
    m_forget = iconButton(QStringLiteral("remove"), tr("Forget the key"), this, [this] { forget(); });
    actions->addWidget(iconButton(QStringLiteral("add"), tr("Add an agent"), this, [this] { edit(true); }));
    for (auto* button : {m_edit, m_check, m_page, m_forget}) {
        actions->addWidget(button);
    }
    actions->addWidget(selectionButtons(m_list, [this](bool all) {
        QStringList ids;
        for (const auto& source : m_services.sources().sources()) {
            if (source.kind == SourceKind::Agent && source.enabled != all && abilitiesOf(source).search) {
                ids.append(source.id);
            }
        }
        setEnabled(ids, all);
    }));
    layout->addLayout(actions);
    connect(&m_services.agentMonitor(), &AgentMonitor::changed, this, &AgentsPanel::refresh);
    refresh();
}

void AgentsPanel::showEvent(QShowEvent* event)
{
    refresh();
    QWidget::showEvent(event);
}

void AgentsPanel::refresh()
{
    QStringList ids;
    for (const auto& agent : selected()) {
        ids.append(agent.id);
    }
    m_filling = true;
    m_list->clear();
    for (const auto& agent : m_services.sources().sources()) {
        if (agent.kind != SourceKind::Agent) {
            continue;
        }
        const auto state = m_services.agentMonitor().state(agent.id);
        const bool needsKey = !agent.auth.isEmpty();
        const bool hasKey = needsKey && !m_services.secrets().read(SecretStore::keyFor(agent)).value_or(Credentials{}).isEmpty();
        const auto usage = m_services.agentUsage().usage(agent.id);
        auto* item = addRow(m_list, {agent.name, Texts::agentState(state.phase), needsKey ? (hasKey ? tr("Stored") : tr("Missing")) : tr("Not needed"),
                                     modelOf(agent).isEmpty() ? protocolName(agent.options[QStringLiteral("protocol")].toString()) : modelOf(agent),
                                     QString::number(usage.requests)}, agent.id);
        item->setToolTip(0, (agent.description + u'\n' + agent.url).toHtmlEscaped());
        item->setToolTip(1, state.detail.toHtmlEscaped());
        item->setToolTip(4, tr("Tokens: %1 read, %2 written").arg(QLocale().toString(usage.inputTokens), QLocale().toString(usage.outputTokens)));
        if (abilitiesOf(agent).search) {
            item->setCheckState(0, agent.enabled ? Qt::Checked : Qt::Unchecked);
        }
        const auto& colors = Theme::colors();
        item->setForeground(1, Texts::isWorking(state.phase) ? colors.success : state.phase == AgentMonitor::Phase::Unknown || state.phase == AgentMonitor::Phase::Checking ? colors.muted : colors.warning);
        item->setSelected(ids.contains(agent.id));
    }
    m_filling = false;
    updateButtons();
}

QList<Source> AgentsPanel::selected() const
{
    QList<Source> agents;
    for (const auto* item : m_list->selectedItems()) {
        if (const Source* agent = m_services.sources().find(item->data(0, Qt::UserRole).toString())) {
            agents.append(*agent);
        }
    }
    return agents;
}

void AgentsPanel::updateButtons()
{
    const auto agents = selected();
    m_edit->setEnabled(agents.size() == 1);
    m_check->setEnabled(!agents.isEmpty());
    m_page->setEnabled(agents.size() == 1 && !agents.first().options[QStringLiteral("keyPage")].toString().isEmpty());
    m_forget->setEnabled(std::ranges::any_of(agents, [](const Source& agent) { return !agent.auth.isEmpty() || agent.origin == SourceOrigin::User; }));
}

void AgentsPanel::setEnabled(const QStringList& ids, bool enabled)
{
    if (!ids.isEmpty() && (!enabled || allowAgents(this, m_services))) {
        if (const auto saved = m_services.sources().setEnabled(ids, enabled); !saved) {
            showError(this, Texts::error(saved.error()));
        }
        if (enabled) {
            QList<Source> agents;
            for (const auto& id : ids) {
                agents.append(*m_services.sources().find(id));
            }
            m_services.agentMonitor().check(agents);
        }
    }
    // Later, because the row that sent the signal is replaced.
    QMetaObject::invokeMethod(this, &AgentsPanel::refresh, Qt::QueuedConnection);
}

void AgentsPanel::edit(bool create)
{
    const auto agents = selected();
    if (!create && agents.size() != 1) {
        return;
    }
    auto& secrets = m_services.secrets();
    const QString key = create ? QString() : secrets.read(SecretStore::keyFor(agents.first())).value_or(Credentials{}).password;
    AgentDialog dialog(create ? nullptr : &agents.first(), key, create ? QStringList() : m_services.agentMonitor().state(agents.first().id).models,
                       secrets.isPersistent(), this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const Source agent = dialog.agent();
    Status saved;
    if (create || agent.toJson() != agents.first().toJson()) {
        const bool enabled = create || agents.first().enabled;
        saved = m_services.sources().save(agent);
        saved = saved && !create ? m_services.sources().setEnabled({agent.id}, enabled) : saved;
    }
    if (saved && !agent.auth.isEmpty()) {
        saved = m_services.setAccount(agent, {{}, dialog.key()});
    }
    if (!saved) {
        showError(this, Texts::error(saved.error()));
        return;
    }
    if (agent.isLocal() || allowAgents(this, m_services)) {
        m_services.agentMonitor().check({agent});
    }
    refresh();
}

void AgentsPanel::check()
{
    const auto agents = selected();
    if (std::ranges::all_of(agents, &Source::isLocal) || allowAgents(this, m_services)) {
        m_services.agentMonitor().check(agents);
    }
}

void AgentsPanel::forget()
{
    const auto agents = selected();
    if (agents.isEmpty() || !confirm(this, tr("Forget the keys of the selected agents? (%1)").arg(agents.size()), tr("The agents that you added are deleted."))) {
        return;
    }
    for (const auto& agent : agents) {
        Status done = agent.auth.isEmpty() ? Status{} : m_services.setAccount(agent, {});
        if (done && agent.origin == SourceOrigin::User) { // Also restores an agent of the catalog.
            done = m_services.sources().remove(agent.id);
        }
        m_services.agentMonitor().forget(agent.id);
        if (!done) {
            showError(this, Texts::error(done.error()));
            break;
        }
    }
    refresh();
}

} // namespace mse
