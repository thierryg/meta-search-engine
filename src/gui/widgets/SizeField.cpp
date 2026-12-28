#include "gui/widgets/SizeField.h"

#include <QHBoxLayout>

namespace mse {
namespace {

constexpr qint64 kUnits[]{1, 1024, 1024 * 1024, 1024 * 1024 * 1024};
constexpr int kMegabyte = 2;

} // namespace

SizeField::SizeField(QWidget* parent) : QWidget(parent), m_number(new QDoubleSpinBox), m_unit(new QComboBox)
{
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    m_number->setObjectName(QStringLiteral("number"));
    m_number->setRange(0, 1e13);
    m_number->setDecimals(2);
    m_number->setSpecialValueText(QStringLiteral("—"));
    m_number->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_number->setMinimumWidth(80);
    m_unit->setObjectName(QStringLiteral("unit"));
    m_unit->addItems({tr("bytes"), QStringLiteral("KiB"), QStringLiteral("MiB"), QStringLiteral("GiB")});
    m_unit->setCurrentIndex(kMegabyte);
    layout->addWidget(m_number, 1);
    layout->addWidget(m_unit);
}

qint64 SizeField::bytes() const
{
    return std::min<qint64>(qint64(m_number->value() * double(kUnits[m_unit->currentIndex()])), qint64{1} << 53);
}

void SizeField::setBytes(qint64 bytes)
{
    int unit = bytes > 0 ? 3 : kMegabyte;
    while (bytes > 0 && unit > 0 && bytes * 4 % kUnits[unit] != 0) { // Quarters fit in two decimals.
        --unit;
    }
    m_unit->setCurrentIndex(unit);
    m_number->setValue(double(bytes) / double(kUnits[unit]));
}

} // namespace mse
