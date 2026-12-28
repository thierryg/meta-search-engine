/// @file Theme.h
/// Colors, style sheet and icons.
#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

class QApplication;

namespace mse {

/// Applies one consistent appearance on every desktop environment.
class Theme
{
public:
    struct Colors
    {
        QColor window, surface, raised, border, text, muted, accent, accentText;
        QColor success, info, warning, error;
        QColor addedLine, removedLine; ///< Backgrounds of the differences.
        QColor accentSoft; ///< Background of what is selected.
    };

    /// Applies the preferences: "system", "light" or "dark", the text size in percent and
    /// the height of the rows. May be called again at any time.
    static void apply(QApplication& application, const QString& mode, int textSize, bool compact);

    [[nodiscard]] static const Colors& colors();
    [[nodiscard]] static bool isDark();

    /// Monochrome icon. The color is looked up when the icon is painted, so
    /// existing icons follow a change of theme.
    [[nodiscard]] static QIcon icon(const QString& name, QColor Colors::*color = &Colors::text);
};

} // namespace mse
