/// @file Switch.h
#pragma once

#include <QAbstractButton>

namespace mse {

/// Flat on/off switch. It works with the mouse and with the keyboard, like a check box.
class Switch final : public QAbstractButton
{
    Q_OBJECT

public:
    /// The screen readers say `name`, because the switch shows no text.
    explicit Switch(const QString& name, QWidget* parent = nullptr);

    [[nodiscard]] QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
};

} // namespace mse
