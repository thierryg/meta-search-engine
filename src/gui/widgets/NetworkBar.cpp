#include "gui/widgets/NetworkBar.h"

#include "gui/Async.h"

#include <QHBoxLayout>

namespace mse {

NetworkBar::NetworkBar(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    setObjectName(QStringLiteral("networkBar"));
    setAttribute(Qt::WA_StyledBackground);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(20, 5, 20, 5);
    layout->setSpacing(18);
    const auto label = [layout](const char* name) {
        auto* text = new QLabel;
        text->setObjectName(QLatin1String(name));
        text->setTextFormat(Qt::PlainText);
        layout->addWidget(text);
        return text;
    };
    m_tor = label("torState");
    m_ed2k = label("ed2kState");
    m_kad = label("kadState");
    layout->addStretch();
    m_speed = label("speeds");
    m_timer.setInterval(2000);
    connect(&m_timer, &QTimer::timeout, this, &NetworkBar::refresh);
    show({});
}

void NetworkBar::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refresh();
    m_timer.start();
}

void NetworkBar::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    m_timer.stop();
}

void NetworkBar::refresh()
{
    if (std::exchange(m_refreshing, true)) {
        return;
    }
    runAsync(this,
             [this] {
                 State state{m_services.tor().state(), m_services.downloads().ed2k().status()};
                 for (const auto& transfer : m_services.downloads().transfers()) {
                     state.download += transfer.downloadSpeed;
                     state.upload += transfer.uploadSpeed;
                     state.active += transfer.isComplete() ? 0 : 1;
                 }
                 state.upload += state.ed2k.uploadSpeed;
                 return state;
             },
             [this](const State& state) {
                 m_refreshing = false;
                 show(state);
             });
}

void NetworkBar::show(const State& state)
{
    m_tor->setText(!state.tor.running ? tr("Tor: stopped")
                   : state.tor.progress < 100 ? tr("Tor: connecting (%1 %)").arg(state.tor.progress) : tr("Tor: connected"));
    m_ed2k->setText(state.ed2k.connected ? tr("eD2k: %1").arg(state.ed2k.server) + (state.ed2k.lowId ? tr(" (low ID)") : QString())
                    : state.ed2k.connecting ? tr("eD2k: connecting") : tr("eD2k: disconnected"));
    m_ed2k->setToolTip(state.ed2k.lowId ? tr("The other users cannot open a connection to this computer. Open the ports in the router.") : QString());
    m_kad->setText(state.ed2k.kadConnected ? tr("Kad: connected") + (state.ed2k.kadFirewalled ? tr(" (firewalled)") : QString())
                   : state.ed2k.kadRunning ? tr("Kad: connecting") : tr("Kad: disconnected"));
    m_speed->setText(QStringLiteral("↓ %1/s   ↑ %2/s").arg(formatSize(state.download), formatSize(state.upload)));
    if (std::exchange(m_active, state.active) != state.active) {
        emit activeChanged(state.active);
    }
}

} // namespace mse
