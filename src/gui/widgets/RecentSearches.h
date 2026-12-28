/// @file RecentSearches.h
#pragma once

#include "core/Services.h"

#include <QWidget>

namespace mse {

/// Buttons that start one of the last searches again, with its filters and its sources.
class RecentSearches final : public QWidget
{
    Q_OBJECT

public:
    explicit RecentSearches(Services& services, QWidget* parent = nullptr);

    void refresh();

signals:
    void chosen(const mse::SearchQuery& query);

private:
    Services& m_services;
    QWidget* m_buttons;
};

} // namespace mse
