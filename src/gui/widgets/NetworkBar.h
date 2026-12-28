/// @file NetworkBar.h
#pragma once

#include "core/Services.h"

#include <QLabel>
#include <QTimer>
#include <QWidget>

namespace mse {

/// Line at the bottom of the window: connections to the networks, and total speeds.
class NetworkBar final : public QWidget
{
    Q_OBJECT

public:
    explicit NetworkBar(Services& services, QWidget* parent = nullptr);

    void refresh();

signals:
    /// The number of unfinished downloads changed.
    void activeChanged(int count);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    struct State
    {
        TorService::State tor;
        Ed2kStatus ed2k;
        qint64 download{0};
        qint64 upload{0};
        int active{0};
    };
    void show(const State& state);

    Services& m_services;
    QTimer m_timer;
    bool m_refreshing{false};
    int m_active{-1};
    QLabel* m_tor;
    QLabel* m_ed2k;
    QLabel* m_kad;
    QLabel* m_speed;
};

} // namespace mse
