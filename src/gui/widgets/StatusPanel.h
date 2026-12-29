/// @file StatusPanel.h
#pragma once

#include "core/Services.h"

#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QWidget>

class QGridLayout;

namespace mse {

/// Shows what works now, and what is missing: the search and the download of each network, the
/// AI agents, the assistant and the protection of the connections.
class StatusPanel final : public QWidget
{
    Q_OBJECT

public:
    explicit StatusPanel(Services& services, QWidget* parent = nullptr);

    void refresh();

signals:
    void familyRequested(mse::SourceGroup group);
    void settingsRequested(mse::SettingSection section);
    /// The user accepted a network, which must now be connected.
    void ed2kRequested();
    void torRequested();
    void checkRequested();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    enum class Light { Off, Busy, On, Problem };
    struct Line
    {
        Light light;
        QString text;
    };
    struct Card
    {
        QWidget* frame;
        QLabel* text;
        QPushButton* button;
    };

    [[nodiscard]] Card createCard(const QString& icon, const QString& title, std::function<void()> action);
    void place();
    static void show(const Card& card, const QList<Line>& lines, const QString& action);
    void display(const TorService::State& tor, const I2pService::State& i2p, const HyphanetNode::State& hyphanet, const Ed2kStatus& ed2k);

    Services& m_services;
    QTimer m_timer;
    bool m_refreshing{false};
    int m_columns{0};
    QGridLayout* m_grid;
    Card m_sites, m_torrents, m_emule, m_tor, m_i2p, m_hyphanet, m_capsules, m_agents, m_assistant, m_security;
};

} // namespace mse
