#include "gui/pages/TrafficPage.h"

#include "core/Files.h"
#include "gui/Async.h"
#include "gui/Texts.h"
#include "gui/Theme.h"
#include "gui/widgets/Widgets.h"

#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPainter>
#include <QPainterPath>
#include <QSplitter>

namespace mse {
namespace {

constexpr int kPoints = 120;
constexpr int kInterval = 1000;

QList<Channel> channels()
{
    QList<Channel> list;
    for (int i = 0; i < kChannels; ++i) {
        list.append(Channel(i));
    }
    return list;
}

/// A sortable cell would need a delegate: the figures are aligned instead.
void setFigure(QTreeWidgetItem* item, int column, const QString& text)
{
    item->setText(column, text);
    item->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
}

/// A value for a spreadsheet, which must not take it for a formula.
QString cell(QString text)
{
    text.replace(u'"', QLatin1String("\"\""));
    const bool formula = !text.isEmpty() && QStringLiteral("=+-@\t").contains(text[0]);
    return u'"' + (formula ? QStringLiteral("'") : QString()) + text + u'"';
}

} // namespace

TrafficGraph::TrafficGraph(QWidget* parent) : QWidget(parent)
{
    setFixedHeight(110);
}

void TrafficGraph::add(qint64 received, qint64 sent)
{
    m_points.append({received, sent});
    if (m_points.size() > kPoints) {
        m_points.removeFirst();
    }
    update();
}

void TrafficGraph::paintEvent(QPaintEvent*)
{
    const auto& colors = Theme::colors();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF area = QRectF(rect()).adjusted(1, 1, -1, -1);
    painter.setPen(QPen(colors.border));
    painter.setBrush(colors.surface);
    painter.drawRoundedRect(area, 8, 8);
    qint64 highest = 1024;
    for (const auto& [received, sent] : std::as_const(m_points)) {
        highest = std::max({highest, received, sent});
    }
    const double step = area.width() / (kPoints - 1);
    const double left = area.right() - step * double(m_points.size() - 1);
    const double height = area.height() - 26;
    const auto curve = [&](auto member, const QColor& color) {
        if (m_points.size() < 2) {
            return;
        }
        QPainterPath path;
        for (qsizetype i = 0; i < m_points.size(); ++i) {
            const QPointF point(left + step * double(i), area.bottom() - 4 - height * double(m_points[i].*member) / double(highest));
            i == 0 ? path.moveTo(point) : path.lineTo(point);
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(color, 2));
        painter.drawPath(path);
    };
    curve(&QPair<qint64, qint64>::first, colors.accent);
    curve(&QPair<qint64, qint64>::second, colors.warning);
    painter.setPen(colors.muted);
    painter.drawText(area.adjusted(10, 4, -10, 0), Qt::AlignTop | Qt::AlignLeft, tr("%1/s").arg(formatSize(highest)));
    painter.drawText(area.adjusted(10, 4, -10, 0), Qt::AlignTop | Qt::AlignRight, tr("Last two minutes"));
}

TrafficPage::TrafficPage(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    setObjectName(QStringLiteral("page"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 14);
    layout->setSpacing(10);
    auto* top = new QHBoxLayout;
    top->addWidget(titleLabel(tr("Traffic")), 1);
    m_total = textLabel();
    m_total->setObjectName(QStringLiteral("trafficTotal"));
    m_total->setTextFormat(Qt::RichText);
    m_total->setWordWrap(false);
    top->addWidget(m_total);
    layout->addLayout(top);
    m_graph = new TrafficGraph;
    layout->addWidget(m_graph);

    auto* splitter = new QSplitter(Qt::Vertical);
    splitter->setChildrenCollapsible(false);
    m_protocols = columnList({tr("Protocol"), tr("Received"), tr("Sent"), tr("Speed in"), tr("Speed out"), tr("Packets in"), tr("Packets out"), tr("Connections")});
    m_protocols->setObjectName(QStringLiteral("protocols"));
    m_protocols->setSelectionMode(QAbstractItemView::NoSelection);
    m_protocols->setMinimumHeight(150);
    for (const auto channel : channels()) {
        addRow(m_protocols, {Texts::channel(channel)}, int(channel));
    }
    splitter->addWidget(m_protocols);

    auto* lower = new QWidget;
    auto* column = new QVBoxLayout(lower);
    column->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    auto* title = new QLabel(tr("Requests"));
    title->setObjectName(QStringLiteral("cardTitle"));
    row->addWidget(title);
    m_filter = new QComboBox;
    m_filter->setObjectName(QStringLiteral("protocolFilter"));
    m_filter->addItem(tr("Every protocol"), -1);
    for (const auto channel : {Channel::Https, Channel::Http, Channel::Tor, Channel::I2p, Channel::Gemini, Channel::Gopher, Channel::Local}) {
        m_filter->addItem(Texts::channel(channel), int(channel));
    }
    connect(m_filter, &QComboBox::currentIndexChanged, this, &TrafficPage::displayJournal);
    row->addWidget(m_filter);
    m_follow = new QCheckBox(tr("Follow"));
    m_follow->setChecked(true);
    row->addWidget(m_follow);
    row->addStretch();
    row->addWidget(iconButton(QStringLiteral("download"), tr("Export"), this, [this] { exportJournal(); }));
    row->addWidget(iconButton(QStringLiteral("remove"), tr("Clear"), this, [this] {
        m_services.traffic().clearJournal();
        displayJournal();
    }));
    column->addLayout(row);
    m_journal = columnList({tr("Site"), tr("Protocol"), tr("Outcome"), tr("Received"), tr("Sent"), tr("Duration"), tr("Time")});
    m_journal->setObjectName(QStringLiteral("journal"));
    column->addWidget(m_journal, 1);
    column->addWidget(selectionButtons(m_journal), 0, Qt::AlignLeft);
    splitter->addWidget(lower);
    splitter->setStretchFactor(1, 1);
    layout->addWidget(splitter, 1);
    layout->addWidget(mutedLabel(tr("Only the traffic of this program, counted by the system and by the engines: nothing is captured, and the content is never shown. "
                                    "The journal stays in memory and disappears when the program closes.")));
    m_timer.setInterval(kInterval);
    connect(&m_timer, &QTimer::timeout, this, &TrafficPage::refresh);
    display();
}

void TrafficPage::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refresh();
    m_timer.start();
}

void TrafficPage::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    m_timer.stop();
    m_before.clear(); // The next speed would cover the whole time without display.
}

void TrafficPage::refresh()
{
    if (std::exchange(m_refreshing, true)) {
        return;
    }
    runAsync(this,
             [this] {
                 m_services.readTraffic();
                 return true;
             },
             [this](bool) {
                 m_refreshing = false;
                 display();
                 if (m_follow->isChecked()) {
                     displayJournal();
                 }
             });
}

void TrafficPage::display()
{
    const QDateTime now = QDateTime::currentDateTime();
    const double seconds = m_last.isValid() ? double(std::max<qint64>(1, m_last.msecsTo(now))) / 1000.0 : 1.0;
    m_last = now;
    QList<TrafficCount> counts;
    quint64 received = 0, sent = 0;
    qint64 speedIn = 0, speedOut = 0;
    for (const auto channel : channels()) {
        const auto count = m_services.traffic().count(channel);
        const int row = int(channel);
        const TrafficCount before = m_before.value(row, count);
        const auto speed = [seconds](quint64 value, quint64 old) { return value > old ? qint64(double(value - old) / seconds) : qint64{0}; };
        const qint64 in = speed(count.received, before.received);
        const qint64 out = speed(count.sent, before.sent);
        auto* item = m_protocols->topLevelItem(row);
        const auto rate = [](qint64 value) { return value > 0 ? tr("%1/s").arg(formatSize(value)) : QStringLiteral("–"); };
        setFigure(item, 1, formatSize(qint64(count.received)));
        setFigure(item, 2, formatSize(qint64(count.sent)));
        setFigure(item, 3, rate(in));
        setFigure(item, 4, rate(out));
        setFigure(item, 5, count.packets ? QLocale().toString(count.packetsIn) : QStringLiteral("–"));
        setFigure(item, 6, count.packets ? QLocale().toString(count.packetsOut) : QStringLiteral("–"));
        setFigure(item, 7, count.connections > 0 ? QLocale().toString(count.connections) : QStringLiteral("–"));
        const bool active = count.received + count.sent > 0;
        for (int column = 0; column < m_protocols->columnCount(); ++column) {
            item->setForeground(column, active ? Theme::colors().text : Theme::colors().muted);
        }
        received += count.received;
        sent += count.sent;
        speedIn += in;
        speedOut += out;
        counts.append(count);
    }
    m_before = counts;
    m_graph->add(speedIn, speedOut);
    m_total->setText(QStringLiteral("<span style='color:%1'>↓ %2</span> &nbsp; <span style='color:%3'>↑ %4</span>")
                         .arg(Theme::colors().accent.name(), tr("%1 received").arg(formatSize(qint64(received))), Theme::colors().warning.name(),
                              tr("%1 sent").arg(formatSize(qint64(sent)))));
}

void TrafficPage::displayJournal()
{
    const int wanted = m_filter->currentData().toInt();
    m_journal->clear();
    for (const auto& entry : m_services.traffic().journal()) {
        if (wanted >= 0 && int(entry.channel) != wanted) {
            continue;
        }
        auto* item = addRow(m_journal, {entry.host, Texts::channel(entry.channel), entry.outcome.left(80)}, {});
        item->setToolTip(2, entry.outcome);
        setFigure(item, 3, formatSize(qint64(entry.received)));
        setFigure(item, 4, formatSize(qint64(entry.sent)));
        setFigure(item, 5, tr("%1 ms").arg(entry.milliseconds));
        item->setText(6, QLocale().toString(entry.date.time(), QStringLiteral("HH:mm:ss")));
        if (entry.failed) {
            item->setForeground(2, Theme::colors().warning);
        }
    }
}

void TrafficPage::exportJournal()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Export"), QStringLiteral("traffic.csv"), QStringLiteral("CSV (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    QStringList lines{QStringLiteral("date,protocol,site,outcome,received,sent,milliseconds")};
    for (const auto& entry : m_services.traffic().journal()) {
        lines.append(QStringList{entry.date.toString(Qt::ISODate), channelId(entry.channel), cell(entry.host), cell(entry.outcome), QString::number(entry.received),
                                 QString::number(entry.sent), QString::number(entry.milliseconds)}.join(u','));
    }
    if (const auto saved = writeFile(path, (lines.join(u'\n') + u'\n').toUtf8()); !saved) {
        showError(this, Texts::error(saved.error()));
    }
}

} // namespace mse
