#include "gui/dialogs/CheckDialog.h"

#include "gui/Downloading.h"
#include "gui/Texts.h"
#include "gui/Theme.h"
#include "gui/widgets/Switch.h"
#include "gui/widgets/Widgets.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QPainter>

namespace mse {
namespace {

using Subject = SystemCheck::Subject;
using State = SystemCheck::State;

enum Column { kName, kSwitch, kState, kTime };

QString nameOf(const SystemCheck::Item& item)
{
    switch (item.subject) {
    case Subject::Dns: return CheckDialog::tr("Names of the sites (DNS)");
    case Subject::Files: return CheckDialog::tr("Download of files");
    case Subject::Torrent: return QStringLiteral("BitTorrent");
    case Subject::Ed2k: return CheckDialog::tr("aMule: eD2k servers");
    case Subject::Kad: return CheckDialog::tr("aMule: Kad network");
    case Subject::Tor: return CheckDialog::tr("Tor, dark web");
    case Subject::I2p: return QStringLiteral("I2P");
    case Subject::Hyphanet: return QStringLiteral("Hyphanet (Freenet)");
    case Subject::Assistant: return CheckDialog::tr("Assistant on this computer");
    case Subject::Agent: return item.name;
    case Subject::Sites: return Texts::group(item.group);
    case Subject::ServerLists: return CheckDialog::tr("Lists of eD2k servers (server.met)");
    }
    return {};
}

/// Title of the lines that belong together.
QString sectionOf(Subject subject)
{
    switch (subject) {
    case Subject::Dns:
    case Subject::Files:
    case Subject::Torrent:
    case Subject::Ed2k:
    case Subject::Kad:
    case Subject::Tor:
    case Subject::I2p:
    case Subject::Hyphanet: return CheckDialog::tr("Networks and engines");
    case Subject::Assistant:
    case Subject::Agent: return CheckDialog::tr("Artificial intelligence");
    case Subject::Sites:
    case Subject::ServerLists: return CheckDialog::tr("Sources");
    }
    return {};
}

QString detailOf(const SystemCheck::Item& item)
{
    if (item.error) {
        return Texts::error(*item.error);
    }
    const bool sites = item.subject == Subject::Sites || item.subject == Subject::ServerLists;
    if (item.state == State::Skipped) {
        return item.subject == Subject::Assistant ? CheckDialog::tr("no model is installed: simple rules read the sentences") : CheckDialog::tr("not enabled");
    }
    if (item.state == State::Running) {
        return item.subject == Subject::Tor ? CheckDialog::tr("connecting (%1 %)").arg(item.done)
               : item.subject == Subject::I2p && item.done > 0 ? CheckDialog::tr("connecting (%1 known computers)").arg(item.done)
               : sites ? CheckDialog::tr("%1 of %2").arg(item.done).arg(item.total) : CheckDialog::tr("connecting");
    }
    switch (item.subject) {
    case Subject::Dns: return item.detail == QLatin1String("system") ? CheckDialog::tr("DNS of the system, not encrypted") : CheckDialog::tr("encrypted (%1)").arg(item.detail);
    case Subject::Files: return CheckDialog::tr("ready, https first");
    case Subject::Torrent: return item.done > 0 ? CheckDialog::tr("connected, port %1").arg(item.done) : CheckDialog::tr("ready, starts with the first torrent");
    case Subject::Ed2k: return CheckDialog::tr("%1, %2 known servers").arg(item.detail).arg(item.done) + (item.total > 0 ? CheckDialog::tr(" (low ID: the port is closed)") : QString());
    case Subject::Kad: return CheckDialog::tr("%1 users").arg(QLocale().toString(item.done)) + (item.total > 0 ? CheckDialog::tr(" (the port is closed)") : QString());
    case Subject::I2p: return CheckDialog::tr("connected, %1 known computers").arg(item.done);
    case Subject::Tor: return CheckDialog::tr("connected");
    case Subject::Sites:
    case Subject::ServerLists: return CheckDialog::tr("%1 of %2 answer").arg(item.done).arg(item.total);
    default: return item.detail.isEmpty() ? CheckDialog::tr("connected") : item.detail;
    }
}

/// The state of the switch: what the program uses now and at each start.
bool isChosen(const SystemCheck::Item& item, Services& services)
{
    const Settings settings = services.settings();
    switch (item.subject) {
    case Subject::Ed2k: return services.isAllowed(SourceGroup::Emule) && settings.ed2kServers;
    case Subject::Kad: return services.isAllowed(SourceGroup::Emule) && settings.ed2kKad;
    case Subject::Tor: return settings.torEnabled || settings.torForEverything;
    case Subject::I2p: return services.isAllowed(SourceGroup::I2p);
    case Subject::Hyphanet: return services.isAllowed(SourceGroup::Hyphanet);
    case Subject::Agent: {
        const Source* agent = services.sources().find(item.id);
        return agent && agent->enabled && (settings.agentsEnabled || agent->isLocal());
    }
    default: return false;
    }
}

/// Colored disk with a sign: a green check mark, a red cross... The sign differs too, for the
/// people who do not distinguish the colors.
QIcon badge(State state)
{
    constexpr int kSide = 16, kScale = 3;
    const auto& colors = Theme::colors();
    QPixmap picture(kSide * kScale, kSide * kScale);
    picture.setDevicePixelRatio(kScale);
    picture.fill(Qt::transparent);
    QPainter painter(&picture);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF disk(1, 1, kSide - 2, kSide - 2);
    const auto pen = [&painter](const QColor& color) { painter.setPen(QPen(color, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)); };
    if (state == State::Skipped || state == State::Running) {
        const QColor color = state == State::Running ? colors.info : colors.muted;
        painter.setPen(QPen(color, 1.4));
        painter.drawEllipse(disk.adjusted(0.5, 0.5, -0.5, -0.5));
        if (state == State::Skipped) {
            pen(color);
            painter.drawLine(QPointF(5.5, 8), QPointF(10.5, 8));
        } else {
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            for (const double x : {5.0, 8.0, 11.0}) {
                painter.drawEllipse(QPointF(x, 8), 1, 1);
            }
        }
    } else {
        painter.setPen(Qt::NoPen);
        painter.setBrush(state == State::Ok ? colors.success : state == State::Partial ? colors.warning : colors.error);
        painter.drawEllipse(disk);
        pen(colors.surface);
        if (state == State::Ok) {
            painter.drawPolyline(QPolygonF{{4.8, 8.3}, {7.1, 10.6}, {11.3, 5.8}});
        } else if (state == State::Partial) {
            painter.drawLine(QPointF(8, 4.6), QPointF(8, 8.6));
            painter.drawPoint(QPointF(8, 11.4));
        } else {
            painter.drawLine(QPointF(5.6, 5.6), QPointF(10.4, 10.4));
            painter.drawLine(QPointF(10.4, 5.6), QPointF(5.6, 10.4));
        }
    }
    return QIcon(picture);
}

bool hasSwitch(Subject subject)
{
    return subject == Subject::Ed2k || subject == Subject::Kad || subject == Subject::Tor || subject == Subject::I2p || subject == Subject::Hyphanet || subject == Subject::Agent;
}

} // namespace

CheckDialog::CheckDialog(Services& services, QWidget* parent) : QDialog(parent), m_services(services), m_check(services)
{
    setWindowTitle(tr("Verification of the connections"));
    resize(780, 700);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(22, 18, 22, 16);
    layout->setSpacing(12);
    m_summary = new QLabel;
    m_summary->setObjectName(QStringLiteral("cardTitle"));
    layout->addWidget(m_summary);
    m_progress = new QProgressBar;
    m_progress->setObjectName(QStringLiteral("checkProgress"));
    m_progress->setRange(0, 100);
    m_progress->setTextVisible(false); // The line above contains it.
    layout->addWidget(m_progress);
    m_list = columnList({tr("Connection"), tr("Enabled"), tr("State"), tr("Time")});
    m_list->setObjectName(QStringLiteral("checks"));
    // The margins of the theme would cut the switches.
    m_list->setStyleSheet(QStringLiteral("QTreeWidget::item { min-height: 26px; padding: 2px 6px; }"));
    m_list->setRootIsDecorated(true);
    m_list->setSelectionMode(QAbstractItemView::NoSelection);
    m_list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(kSwitch, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(kState, QHeaderView::Stretch);
    layout->addWidget(m_list, 1);
    layout->addWidget(mutedLabel(tr("A switch applies now and at each start of the program.")));
    auto* row = new QHBoxLayout;
    m_atStart = new QCheckBox(tr("Show at every start"));
    m_atStart->setChecked(services.settings().showCheck);
    connect(m_atStart, &QCheckBox::toggled, this, [this](bool on) {
        Settings settings = m_services.settings();
        settings.showCheck = on;
        static_cast<void>(m_services.setSettings(settings));
    });
    row->addWidget(m_atStart, 1);
    m_again = iconButton(QStringLiteral("refresh"), tr("Check again"), this, [this] { start(); });
    m_again->setObjectName(QStringLiteral("checkAgain"));
    row->addWidget(m_again);
    auto* close = new QPushButton(tr("Continue"));
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    row->addWidget(close);
    layout->addLayout(row);
    connect(&m_check, &SystemCheck::changed, this, &CheckDialog::display);
    m_refresh.setInterval(3000);
    connect(&m_refresh, &QTimer::timeout, this, [this] {
        if (isVisible()) {
            m_check.refresh();
        }
    });
    m_refresh.start();
}

void CheckDialog::start()
{
    m_list->clear();
    m_switches.clear();
    m_check.start();
    display();
}

void CheckDialog::addSwitch(QTreeWidgetItem* line, const SystemCheck::Item& item)
{
    auto* toggle = new Switch(nameOf(item));
    toggle->setObjectName(QStringLiteral("switch-") + (item.subject == Subject::Agent ? item.id : QString::number(int(item.subject))));
    const bool everything = m_services.settings().torForEverything && (item.subject != Subject::Hyphanet || m_services.usesHyphanetNode()) && item.subject != Subject::Agent;
    toggle->setEnabled(!everything);
    toggle->setToolTip(everything ? tr("The settings send everything through Tor.") : tr("Use %1 now and at each start of the program").arg(nameOf(item)));
    connect(toggle, &QAbstractButton::clicked, this, [this, item, toggle](bool on) {
        if (!choose(item, on)) {
            toggle->setChecked(!on);
            return;
        }
        m_check.restart(item.subject, item.id);
        display();
        emit choiceChanged();
    });
    m_list->setItemWidget(line, kSwitch, toggle);
}

bool CheckDialog::choose(const SystemCheck::Item& item, bool on)
{
    const Settings before = m_services.settings();
    if (item.subject == Subject::Agent) {
        const Source* agent = m_services.sources().find(item.id);
        if (!agent || (on && !agent->isLocal() && !allowAgents(this, m_services))) {
            return false;
        }
        if (on && !agent->isLocal() && !before.agentsEnabled) {
            // The agreement must not start other agents, which were ticked but showed "off".
            QStringList others;
            for (const auto& source : m_services.sources().sources()) {
                if (source.kind == SourceKind::Agent && source.enabled && !source.isLocal()) {
                    others.append(source.id);
                }
            }
            static_cast<void>(m_services.sources().setEnabled(others, false));
        }
        if (const auto saved = m_services.sources().setEnabled({item.id}, on); !saved) {
            showError(this, Texts::error(saved.error()));
            return false;
        }
    }
    if (on && !before.ed2kEnabled && (item.subject == Subject::Ed2k || item.subject == Subject::Kad)) {
        // Before the agreement, which connects at once: the other network must not start.
        Settings only = before;
        only.ed2kServers = item.subject == Subject::Ed2k;
        only.ed2kKad = item.subject == Subject::Kad;
        static_cast<void>(m_services.setSettings(only));
    }
    const auto family = item.subject == Subject::Tor ? SourceGroup::Onion : item.subject == Subject::I2p ? SourceGroup::I2p
                        : item.subject == Subject::Hyphanet ? SourceGroup::Hyphanet : SourceGroup::Emule;
    if (on && item.subject != Subject::Agent && !allowFamily(this, m_services, family)) {
        static_cast<void>(m_services.setSettings(before));
        return false;
    }
    Settings settings = m_services.settings();
    settings.checkAtStart = settings.checkAtStart || on; // Else nothing connects at the start.
    switch (item.subject) {
    case Subject::Tor: settings.torEnabled = on; break;
    case Subject::I2p: settings.i2pEnabled = on; break;
    case Subject::Hyphanet: settings.hyphanetEnabled = on; break;
    case Subject::Ed2k:
    case Subject::Kad: {
        // The first network that is switched on does not start the other one.
        const bool kad = item.subject == Subject::Kad;
        settings.ed2kServers = kad ? before.ed2kEnabled && before.ed2kServers : on;
        settings.ed2kKad = kad ? on : before.ed2kEnabled && before.ed2kKad;
        settings.ed2kEnabled = settings.ed2kServers || settings.ed2kKad;
        if (!settings.ed2kEnabled) { // The button "Connect" of the other pages starts both.
            settings.ed2kServers = settings.ed2kKad = true;
        }
        break;
    }
    default: break;
    }
    if (const auto saved = m_services.setSettings(settings); !saved) {
        showError(this, Texts::error(saved.error()));
        return false;
    }
    return true;
}

void CheckDialog::display()
{
    const auto& items = m_check.items();
    int working = 0, wrong = 0;
    // The first display creates the lines, and the next ones only change their texts.
    const bool create = m_list->topLevelItemCount() == 0;
    QHash<QString, QTreeWidgetItem*> sections;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        sections.insert(m_list->topLevelItem(i)->text(0), m_list->topLevelItem(i));
    }
    QHash<QTreeWidgetItem*, int> next;
    for (int index = 0; index < items.size(); ++index) {
        const auto& item = items[index];
        const QString title = sectionOf(item.subject);
        auto*& section = sections[title];
        if (!section) {
            section = new QTreeWidgetItem(m_list, {title});
            section->setExpanded(true);
        }
        const int position = next[section]++;
        auto* line = create ? new QTreeWidgetItem(section) : section->child(position);
        if (!line) {
            continue;
        }
        const auto& colors = Theme::colors();
        const QColor color = item.state == State::Ok ? colors.success : item.state == State::Running ? colors.info : item.state == State::Skipped ? colors.muted : item.state == State::Partial ? colors.warning : colors.error;
        line->setText(0, nameOf(item));
        if (create && hasSwitch(item.subject)) {
            addSwitch(line, item);
            m_switches.insert(index, static_cast<Switch*>(m_list->itemWidget(line, kSwitch)));
        }
        if (auto* toggle = m_switches.value(index)) {
            toggle->setChecked(isChosen(item, m_services)); // "clicked" is not emitted.
        }
        line->setIcon(kState, badge(item.state));
        line->setData(kState, Qt::UserRole, int(item.state));
        line->setText(kState, detailOf(item));
        line->setToolTip(kState, item.problems.isEmpty() ? detailOf(item) : item.problems.join(u'\n'));
        line->setForeground(kState, color);
        line->setText(kTime, item.milliseconds > 0 ? tr("%1 s").arg(QLocale().toString(double(item.milliseconds) / 1000.0, 'f', 1)) : QString());
        // The sites without an answer are listed below their line.
        while (line->childCount() < item.problems.size()) {
            new QTreeWidgetItem(line);
        }
        for (int i = 0; i < line->childCount(); ++i) {
            line->child(i)->setText(0, item.problems.value(i));
            line->child(i)->setHidden(i >= item.problems.size());
        }
        working += item.state == State::Ok || item.state == State::Partial ? 1 : 0;
        wrong += item.state == State::Failed ? 1 : 0;
    }
    const bool running = m_check.isRunning();
    m_progress->setValue(m_check.progress());
    m_again->setEnabled(!running);
    m_summary->setText(running ? tr("Verification in progress: %1 %. You can already search.").arg(m_check.progress())
                       : wrong > 0 ? tr("%1 connections work, %2 have a problem").arg(working).arg(wrong) : tr("%1 connections work").arg(working));
}

} // namespace mse
