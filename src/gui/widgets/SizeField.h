/// @file SizeField.h
#pragma once

#include <QComboBox>
#include <QDoubleSpinBox>

namespace mse {

/// Number with a unit, from bytes to GiB. 0 means "no limit".
class SizeField final : public QWidget
{
    Q_OBJECT

public:
    explicit SizeField(QWidget* parent = nullptr);

    [[nodiscard]] qint64 bytes() const;
    /// Chooses the largest unit that shows the exact value.
    void setBytes(qint64 bytes);

private:
    QDoubleSpinBox* m_number;
    QComboBox* m_unit;
};

} // namespace mse
