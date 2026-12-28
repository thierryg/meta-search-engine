/// @file TrafficPage.h
#pragma once

#include "core/Services.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QTimer>
#include <QTreeWidget>

namespace mse {

/// Curves of the last two minutes.
class TrafficGraph final : public QWidget
{
    Q_OBJECT

public:
    explicit TrafficGraph(QWidget* parent = nullptr);
    /// Bytes per second.
    void add(qint64 received, qint64 sent);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QList<QPair<qint64, qint64>> m_points;
};

/// What enters and leaves the program, for each protocol, with the journal of the requests.
class TrafficPage final : public QWidget
{
    Q_OBJECT

public:
    explicit TrafficPage(Services& services, QWidget* parent = nullptr);

    void refresh();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void display();
    void displayJournal();
    void exportJournal();

    Services& m_services;
    QTimer m_timer;
    bool m_refreshing{false};
    QDateTime m_last;
    QList<TrafficCount> m_before;
    TrafficGraph* m_graph;
    QLabel* m_total;
    QTreeWidget* m_protocols;
    QTreeWidget* m_journal;
    QComboBox* m_filter;
    QCheckBox* m_follow;
};

} // namespace mse
