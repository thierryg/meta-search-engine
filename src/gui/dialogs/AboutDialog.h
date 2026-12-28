/// @file AboutDialog.h
#pragma once

#include <QDialog>

namespace mse {

/// Version, address of the project on GitHub and license.
class AboutDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit AboutDialog(QWidget* parent = nullptr);
};

} // namespace mse
