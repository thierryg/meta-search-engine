#include "gui/widgets/Switch.h"

#include "gui/Theme.h"

#include <QPainter>

namespace mse {
namespace {

constexpr QSize kTrack{32, 16};
constexpr int kMargin = 2; ///< Room for the outline of the keyboard focus.

} // namespace

Switch::Switch(const QString& name, QWidget* parent) : QAbstractButton(parent)
{
    setCheckable(true);
    setAccessibleName(name);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

QSize Switch::sizeHint() const
{
    return kTrack + QSize(2 * kMargin, 2 * kMargin);
}

void Switch::paintEvent(QPaintEvent* /*event*/)
{
    const auto& colors = Theme::colors();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(isEnabled() ? 1.0 : 0.45);
    QRectF track(QPointF(), kTrack);
    track.moveCenter(QRectF(rect()).center());
    if (hasFocus()) {
        painter.setPen(QPen(colors.accent, 1.5));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(track.adjusted(-1.2, -1.2, 1.2, 1.2), track.height() / 2 + 1, track.height() / 2 + 1);
    }
    // The position and the outline differ too: the color is not the only sign.
    painter.setPen(QPen(isChecked() ? colors.accent : colors.muted, 1.5));
    painter.setBrush(isChecked() ? colors.accent : colors.surface);
    track.adjust(1, 1, -1, -1);
    painter.drawRoundedRect(track, track.height() / 2, track.height() / 2);
    const double side = track.height() - 6;
    const double left = isChecked() ? track.right() - side - 3 : track.left() + 3;
    painter.setPen(Qt::NoPen);
    painter.setBrush(isChecked() ? colors.accentText : colors.muted);
    painter.drawEllipse(QRectF(left, track.top() + 3, side, side));
}

} // namespace mse
