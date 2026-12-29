#include "gui/widgets/StatusPanel.h"

#include "gui/Async.h"
#include "gui/Downloading.h"
#include "gui/Texts.h"
#include "gui/Theme.h"
#include "gui/widgets/Widgets.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QRegularExpression>

namespace mse {
namespace {

constexpr int kCardWidth = 270;
constexpr int kMaxAgents = 4;

} // namespace

StatusPanel::StatusPanel(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    setObjectName(QStringLiteral("pageContent"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 6, 0, 0);
    auto* title = new QLabel(tr("What works now"));
    title->setObjectName(QStringLiteral("cardTitle"));
    auto* head = new QHBoxLayout;
    head->addWidget(title, 1);
    auto* check = iconButton(QStringLiteral("pulse"), tr("Check everything"), this, [this] { emit checkRequested(); });
    check->setObjectName(QStringLiteral("checkButton"));
    head->addWidget(check);
    layout->addLayout(head);
    m_grid = new QGridLayout;
    m_grid->setSpacing(12);
    layout->addLayout(m_grid);
    layout->addStretch();
    const auto family = [this](SourceGroup group) { return [this, group] { emit familyRequested(group); }; };
    const auto section = [this](SettingSection target) { return [this, target] { emit settingsRequested(target); }; };
    m_sites = createCard(QStringLiteral("sources"), tr("Sites and archives"), family(SourceGroup::Web));
    m_torrents = createCard(QStringLiteral("torrent"), Texts::family(SourceGroup::Torrent), family(SourceGroup::Torrent));
    m_emule = createCard(QStringLiteral("emule"), Texts::family(SourceGroup::Emule), [this] {
        if (m_services.settings().ed2kEnabled) {
            emit familyRequested(SourceGroup::Emule);
        } else if (allowFamily(this, m_services, SourceGroup::Emule)) {
            emit ed2kRequested();
            refresh();
        }
    });
    m_tor = createCard(QStringLiteral("onion"), Texts::family(SourceGroup::Onion), [this] {
        if (m_services.settings().torEnabled) {
            emit familyRequested(SourceGroup::Onion);
        } else if (allowFamily(this, m_services, SourceGroup::Onion)) {
            emit torRequested();
            refresh();
        }
    });
    const auto network = [this](SourceGroup group) {
        return [this, group] {
            if (m_services.isAllowed(group)) {
                emit familyRequested(group);
            } else if (allowFamily(this, m_services, group)) {
                emit torRequested(); // Connects every enabled network.
                refresh();
            }
        };
    };
    m_i2p = createCard(QStringLiteral("i2p"), Texts::family(SourceGroup::I2p), network(SourceGroup::I2p));
    m_hyphanet = createCard(QStringLiteral("hyphanet"), Texts::family(SourceGroup::Hyphanet), network(SourceGroup::Hyphanet));
    m_capsules = createCard(QStringLiteral("capsule"), Texts::family(SourceGroup::Capsule), family(SourceGroup::Capsule));
    m_agents = createCard(QStringLiteral("agent"), Texts::group(SourceGroup::Ai), section(SettingSection::Agents));
    m_assistant = createCard(QStringLiteral("assistant"), tr("Assistant on this computer"), section(SettingSection::Assistant));
    m_security = createCard(QStringLiteral("shield"), tr("Encryption"), section(SettingSection::Network));
    connect(&m_services.agentMonitor(), &AgentMonitor::changed, this, &StatusPanel::refresh);
    m_timer.setInterval(2000);
    connect(&m_timer, &QTimer::timeout, this, &StatusPanel::refresh);
    display({}, {}, {}, {});
    place();
}

StatusPanel::Card StatusPanel::createCard(const QString& icon, const QString& title, std::function<void()> action)
{
    auto* frame = new QFrame;
    frame->setObjectName(QStringLiteral("tile"));
    auto* layout = new QVBoxLayout(frame);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(8);
    auto* head = new QHBoxLayout;
    head->setSpacing(9);
    auto* picture = new QLabel;
    picture->setPixmap(Theme::icon(icon, &Theme::Colors::accent).pixmap(22, 22));
    auto* name = new QLabel(title);
    name->setObjectName(QStringLiteral("cardTitle"));
    head->addWidget(picture);
    head->addWidget(name, 1);
    layout->addLayout(head);
    auto* text = new QLabel;
    text->setTextFormat(Qt::RichText); // For the colors of the lights: the texts are escaped.
    text->setWordWrap(true);
    layout->addWidget(text, 1, Qt::AlignTop);
    auto* button = new QPushButton;
    QObject::connect(button, &QPushButton::clicked, this, std::move(action));
    layout->addWidget(button, 0, Qt::AlignLeft);
    return {frame, text, button};
}

void StatusPanel::show(const Card& card, const QList<Line>& lines, const QString& action)
{
    const auto& colors = Theme::colors();
    QStringList rows;
    for (const auto& line : lines) {
        const QColor color = line.light == Light::On ? colors.success : line.light == Light::Busy ? colors.info : line.light == Light::Problem ? colors.warning : colors.muted;
        rows.append(QStringLiteral("<tr><td style='color:%1; padding-right:7px'>%2</td><td>%3</td></tr>")
                        .arg(color.name(), line.light == Light::Off ? QStringLiteral("○") : QStringLiteral("●"), line.text.toHtmlEscaped()));
    }
    const QString html = QStringLiteral("<table cellspacing='0' cellpadding='1'>%1</table>").arg(rows.join(QString()));
    if (card.text->text() != html) {
        card.text->setText(html);
    }
    card.button->setText(action);
}

void StatusPanel::place()
{
    const int columns = std::clamp((width() + m_grid->spacing()) / kCardWidth, 1, 4);
    if (columns == m_columns) {
        return;
    }
    const Card* const cards[]{&m_sites, &m_torrents, &m_emule, &m_tor, &m_i2p, &m_hyphanet, &m_capsules, &m_agents, &m_assistant, &m_security};
    for (int i = 0; i < int(std::size(cards)); ++i) {
        m_grid->addWidget(cards[i]->frame, i / columns, i % columns);
    }
    for (int column = 0; column < std::max(columns, m_columns); ++column) {
        m_grid->setColumnStretch(column, column < columns ? 1 : 0);
    }
    m_columns = columns;
}

void StatusPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    place();
}

void StatusPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refresh();
    m_timer.start();
}

void StatusPanel::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    m_timer.stop();
}

void StatusPanel::refresh()
{
    if (std::exchange(m_refreshing, true)) {
        return;
    }
    using State = std::tuple<TorService::State, I2pService::State, HyphanetNode::State, Ed2kStatus>;
    runAsync(this, [this]() -> State { return {m_services.tor().state(), m_services.i2p().state(), m_services.hyphanet().state(), m_services.downloads().ed2k().status()}; },
             [this](const State& state) {
                 m_refreshing = false;
                 std::apply([this](const auto&... each) { display(each...); }, state);
             });
}

void StatusPanel::display(const TorService::State& tor, const I2pService::State& i2p, const HyphanetNode::State& hyphanet, const Ed2kStatus& ed2k)
{
    const Settings settings = m_services.settings();
    const QString choose = tr("Choose the sources");
    const auto step = [](const QString& name, const QString& state) { return QStringLiteral("%1: %2").arg(name, state); };
    const auto sources = [this](std::initializer_list<SourceGroup> groups) {
        int count = 0;
        for (const auto group : groups) {
            count += m_services.enabledIn(group);
        }
        return Line{count > 0 ? Light::On : Light::Off, tr("Search: %1 sources").arg(count)};
    };

    show(m_sites, {sources({SourceGroup::Web, SourceGroup::Media, SourceGroup::Software, SourceGroup::Ebook, SourceGroup::Abandonware}),
                   {Light::On, tr("Download: ready")}}, choose);

    // The sites find the torrents. The files come from another network.
    show(m_torrents, {sources({SourceGroup::Torrent}),
                      settings.torForEverything ? Line{Light::Off, tr("Download: disabled, because everything goes through Tor")}
                                                : Line{Light::On, settings.torrentEncrypt ? tr("Download: ready, encrypted") : tr("Download: ready")}}, choose);

    // One network for both steps.
    const bool connected = ed2k.connected || ed2k.kadConnected;
    const QString networks = QStringList{ed2k.connected ? QStringLiteral("eD2k") : QString(), ed2k.kadConnected ? QStringLiteral("Kad") : QString()}
                                 .filter(QRegularExpression(QStringLiteral("."))).join(QStringLiteral(" + "));
    const Light light = connected ? Light::On : settings.ed2kEnabled ? Light::Busy : Light::Off;
    const QString state = connected ? networks : settings.ed2kEnabled ? tr("connecting") : tr("not connected");
    show(m_emule, {{light, step(tr("Search"), state)}, {light, step(tr("Download"), state)}}, settings.ed2kEnabled ? choose : tr("Connect"));

    const bool torReady = tor.running && tor.progress >= 100;
    show(m_tor, {{torReady ? Light::On : tor.running ? Light::Busy : Light::Off,
                  torReady ? tr("Network: connected") : tor.running ? tr("Network: connecting (%1 %)").arg(tor.progress)
                  : settings.torEnabled ? tr("Network: starts with the first search") : tr("Network: not connected")},
                 settings.torEnabled ? sources({SourceGroup::Onion}) : Line{Light::Off, step(tr("Search"), tr("not connected"))}},
         settings.torEnabled ? choose : tr("Connect"));

    const bool i2pAllowed = m_services.isAllowed(SourceGroup::I2p);
    show(m_i2p, {{i2p.ready ? Light::On : i2p.running ? Light::Busy : Light::Off,
                  i2p.ready ? tr("Network: connected") : i2p.running ? tr("Network: connecting (%1 computers)").arg(i2p.routers)
                  : i2pAllowed ? tr("Network: starts with the first search") : tr("Network: not connected")},
                 i2pAllowed ? sources({SourceGroup::I2p}) : Line{Light::Off, step(tr("Search"), tr("not connected"))}},
         i2pAllowed ? choose : tr("Connect"));
    const bool hyphanetAllowed = m_services.isAllowed(SourceGroup::Hyphanet);
    QList<Line> hyphanetLines;
    if (m_services.usesHyphanetNode()) {
        hyphanetLines.append({hyphanet.isReady() ? Light::On : hyphanet.running ? Light::Busy : Light::Off,
                              hyphanet.isReady() ? tr("Network: connected") : hyphanet.running ? tr("Network: connecting (%1 computers)").arg(hyphanet.peers)
                              : hyphanetAllowed ? tr("Network: starts with the first search") : tr("Network: not connected")});
    }
    hyphanetLines.append(hyphanetAllowed ? sources({SourceGroup::Hyphanet}) : Line{Light::Off, step(tr("Search"), tr("not connected"))});
    show(m_hyphanet, hyphanetLines, hyphanetAllowed ? choose : tr("Connect"));
    show(m_capsules, {sources({SourceGroup::Capsule})}, choose);

    QList<Line> agents;
    int more = 0;
    for (const auto& source : m_services.sources().sources()) {
        if (source.kind != SourceKind::Agent || !source.enabled) {
            continue;
        }
        if (agents.size() >= kMaxAgents) {
            ++more;
            continue;
        }
        const auto known = m_services.agentMonitor().state(source.id);
        agents.append({Texts::isWorking(known.phase) ? Light::On : known.phase == AgentMonitor::Phase::Checking ? Light::Busy
                       : known.phase == AgentMonitor::Phase::Unknown ? Light::Off : Light::Problem,
                       step(source.name, Texts::agentState(known.phase))});
    }
    if (more > 0) {
        agents.append({Light::Off, QStringLiteral("+%1").arg(more)});
    }
    if (agents.isEmpty()) {
        agents.append({Light::Off, tr("No agent is chosen")});
    }
    show(m_agents, agents, tr("Set up"));

    const QString model = m_services.assistantModel();
    show(m_assistant, {model.isEmpty() ? Line{Light::Off, tr("No model: simple rules read the sentences")} : Line{Light::On, model}},
         model.isEmpty() ? tr("Choose a model") : tr("Set up"));

    const QString dns = settings.dns == QLatin1String("system") ? tr("Names of the sites: not encrypted") : tr("Names of the sites: encrypted DNS");
    show(m_security, {{Light::On, settings.tls13Only ? tr("Searches: https with TLS 1.3") : tr("Searches: https, TLS 1.2 or 1.3")},
                      settings.torForEverything ? Line{Light::On, tr("Everything goes through Tor")}
                                                : Line{settings.dns == QLatin1String("system") ? Light::Problem : Light::On, dns}}, tr("Set up"));
}

} // namespace mse
