#include "gui/widgets/ProgressDelegate.h"

#include "gui/Theme.h"

#include <QApplication>
#include <QPainter>

namespace mse {

void ProgressDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    QStyleOptionViewItem item = option;
    initStyleOption(&item, index);
    const QString text = std::exchange(item.text, QString());
    const QStyle* style = item.widget ? item.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &item, painter, item.widget); // Background and selection.

    const double value = std::clamp(index.data(Qt::UserRole).toDouble(), 0.0, 1.0);
    const int textWidth = item.fontMetrics.horizontalAdvance(QStringLiteral("100,0 %"));
    const QRect area = item.rect.adjusted(6, 0, -6, 0);
    const QRectF bar(area.left(), area.center().y() - 3, std::max(10, area.width() - textWidth - 8), 7);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(Theme::colors().border);
    painter->drawRoundedRect(bar, 3.5, 3.5);
    if (value > 0) {
        painter->setClipRect(QRectF(bar.left(), bar.top(), bar.width() * value, bar.height()));
        painter->setBrush(value < 1 ? Theme::colors().accent : Theme::colors().success);
        painter->drawRoundedRect(bar, 3.5, 3.5);
        painter->setClipping(false);
    }
    painter->setPen(Theme::colors().text);
    painter->drawText(area, Qt::AlignRight | Qt::AlignVCenter, text);
    painter->restore();
}

QSize ProgressDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    const QSize size = QStyledItemDelegate::sizeHint(option, index);
    return {option.fontMetrics.horizontalAdvance(QStringLiteral("100,0 %")) + 130, size.height()};
}

} // namespace mse
