/// @file ProgressDelegate.h
#pragma once

#include <QStyledItemDelegate>

namespace mse {

/// Draws a bar and its percentage. The value, from 0 to 1, has the role Qt::UserRole.
class ProgressDelegate final : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};

} // namespace mse
