#include "gui/Theme.h"

#include <QApplication>
#include <QGuiApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QStyleFactory>
#include <QSvgRenderer>

namespace mse {
namespace {

Theme::Colors g_colors;
bool g_dark = false;

Theme::Colors lightColors()
{
    return {QColor(0xf5f7f9), QColor(0xffffff), QColor(0xebeff3), QColor(0xdde3e9),
            QColor(0x14202b), QColor(0x55636f), QColor(0x0f766e), QColor(0xffffff),
            QColor(0x1f7a45), QColor(0x2563a8), QColor(0x96600a), QColor(0xb3261e),
            QColor(0xe3f5ea), QColor(0xfce8e6), QColor(0xdff1ee)};
}

Theme::Colors darkColors()
{
    return {QColor(0x10151a), QColor(0x181f25), QColor(0x232c34), QColor(0x2f3a44),
            QColor(0xe6ebef), QColor(0x9aa9b6), QColor(0x3cc7b6), QColor(0x06201d),
            QColor(0x5fc98a), QColor(0x74b0f0), QColor(0xe5b04f), QColor(0xf2867e),
            QColor(0x17362a), QColor(0x44242a), QColor(0x17332f)};
}

/// Flat style: surfaces are separated by their color, not by lines or shadows. Only the fields
/// have a border, because they receive a text.
QString styleSheet(const Theme::Colors& c, int rowPadding)
{
    QString sheet = QStringLiteral(R"(
QMainWindow, QDialog, QWizard, QWizardPage, #page, #pageContent { background: @window; }
QToolTip { background: @text; color: @surface; border: none; padding: 6px 8px; }
#sidebar { background: @surface; border: none; }
#brand { font-size: 11pt; font-weight: 700; }
#navigation, #sections, #families { background: transparent; border: none; outline: none; }
#navigation::item, #sections::item, #families::item { padding: 0 12px; margin: 2px 10px; border-radius: 8px; }
#sections::item, #families::item { margin: 1px 8px 1px 0; }
#contents { padding: 8px; outline: none; }
#contents::item { padding: 6px 10px; border-radius: 8px; }
#contents::item:selected { background: @accentSoft; color: @accent; }
#navigation::item:hover, #sections::item:hover, #families::item:hover { background: @raised; }
#navigation::item:selected, #sections::item:selected, #families::item:selected { background: @accentSoft; color: @accent; }
#networkBar { background: @surface; }
#networkBar QLabel { color: @muted; }
#card, #tile { background: @surface; border: none; border-radius: 12px; }
#cardTitle { font-weight: 600; }
#pageTitle { font-size: 17pt; font-weight: 700; }
#hero { font-size: 21pt; font-weight: 700; }
#muted { color: @muted; }
#mono { font-family: monospace; color: @muted; }
#errorText { color: @error; }
#banner { background: @surface; border: 1px solid @warning; border-radius: 10px; }
#searchBox { background: @surface; border: 2px solid @border; border-radius: 14px; }
#searchBox[active="true"] { border-color: @accent; }
#searchBox QLineEdit { border: none; background: transparent; font-size: 13pt; padding: 4px 6px; }
#searchBox QPushButton { padding: 9px 18px; border-radius: 9px; }
#popup { background: @surface; border: 1px solid @border; border-radius: 10px; }
QTreeView { outline: none; }
QTreeView::item { padding: @rowpx 6px; border: none; }
QTreeView::item:hover { background: @window; }
QTreeView::item:selected { background: @accentSoft; color: @text; }
QTabWidget::pane { border: none; }
QTabBar { background: transparent; }
QTabBar::tab { background: transparent; border: none; border-bottom: 3px solid transparent;
               padding: 8px 4px; margin-right: 20px; color: @muted; }
QTabBar::tab:selected { color: @accent; border-bottom-color: @accent; font-weight: 600; }
QTabBar::tab:hover { color: @text; }
QProgressBar { background: @raised; border: none; border-radius: 3px; max-height: 6px; }
QProgressBar::chunk { background: @accent; border-radius: 3px; }
QSplitter::handle { background: transparent; }
QMenu { background: @surface; border: 1px solid @border; border-radius: 8px; padding: 6px; }
QMenu::item { padding: 7px 24px 7px 10px; border-radius: 6px; }
QMenu::item:selected { background: @raised; }
QMenu::item:disabled { color: @muted; }
QMenu::separator { height: 1px; background: @border; margin: 4px 6px; }
QPushButton { background: @raised; border: 1px solid transparent; border-radius: 8px; padding: 7px 14px; }
QPushButton:hover { background: @border; }
QPushButton:pressed { background: @accentSoft; }
QPushButton:focus, QToolButton:focus { border-color: @accent; }
QPushButton:disabled { color: @muted; background: transparent; border-color: @raised; }
QPushButton:checked { background: @accentSoft; color: @accent; }
QPushButton[primary="true"] { background: @accent; color: @accentText; font-weight: 600; }
QPushButton[primary="true"]:disabled { background: @raised; color: @muted; }
QPushButton[chip="true"], QToolButton[chip="true"] { background: @surface; border: 1px solid @border; border-radius: 13px; padding: 5px 13px; }
QPushButton[chip="true"]:hover, QToolButton[chip="true"]:hover { border-color: @muted; }
QPushButton[chip="true"]:checked, QToolButton[chip="true"]:checked { background: @accentSoft; border-color: @accent; color: @accent; }
QPushButton[chip="true"]:focus, QToolButton[chip="true"]:focus { border-color: @accent; }
QPushButton[chip="active"] { background: @accentSoft; color: @accent; border-radius: 12px; padding: 3px 10px; }
QToolButton[chip="true"][popupMode="1"] { padding-right: 27px; }
QToolButton[off="true"] { color: @muted; }
QToolButton { background: transparent; border: 1px solid transparent; border-radius: 8px; padding: 5px; }
QToolButton:hover { background: @raised; }
QToolButton::menu-button { background: transparent; border: none; width: 24px; }
QToolButton::menu-arrow { image: url(:/meta-search-engine/icons/chevron.svg); width: 12px; height: 12px; }
QLineEdit, QComboBox, QAbstractSpinBox, QPlainTextEdit, QTextBrowser {
    background: @surface; border: 1px solid @border; border-radius: 8px;
    selection-background-color: @accent; selection-color: @accentText; }
QListWidget, QTreeView { background: @surface; border: none; border-radius: 12px;
    selection-background-color: @accentSoft; selection-color: @text; }
#popup QTreeView { border-radius: 0; }
QLineEdit, QComboBox, QAbstractSpinBox { padding: 6px 9px; min-height: 20px; }
QLineEdit:focus, QComboBox:focus, QAbstractSpinBox:focus, QPlainTextEdit:focus { border-color: @accent; }
QLineEdit[invalid="true"] { border-color: @error; }
QComboBox::drop-down, QDateEdit::drop-down { border: none; width: 22px; }
QComboBox::down-arrow, QDateEdit::down-arrow { image: url(:/meta-search-engine/icons/chevron.svg); width: 12px; height: 12px;
    margin-right: 8px; }
QSpinBox::up-button, QSpinBox::down-button { background: transparent; border: none; width: 20px; }
QSpinBox::up-arrow { image: url(:/meta-search-engine/icons/chevron-up.svg); width: 10px; height: 10px; }
QSpinBox::down-arrow { image: url(:/meta-search-engine/icons/chevron.svg); width: 10px; height: 10px; }
QComboBox QAbstractItemView { background: @surface; border: 1px solid @border; border-radius: 0;
    selection-background-color: @raised; selection-color: @text; outline: none; }
QHeaderView { background: transparent; }
QHeaderView::section { background: transparent; color: @muted; border: none;
    border-bottom: 1px solid @border; padding: 9px 6px; font-weight: 600; text-align: left; }
QScrollArea { border: none; background: transparent; }
QScrollBar:vertical { background: transparent; width: 10px; }
QScrollBar::handle:vertical { background: @border; border-radius: 5px; min-height: 30px; }
QScrollBar:horizontal { background: transparent; height: 10px; }
QScrollBar::handle:horizontal { background: @border; border-radius: 5px; min-width: 30px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
)");
    const QList<QPair<QString, QColor>> variables{
        {QStringLiteral("@accentText"), c.accentText},
        {QStringLiteral("@accentSoft"), c.accentSoft},
        {QStringLiteral("@accent"), c.accent},
        {QStringLiteral("@window"), c.window},
        {QStringLiteral("@surface"), c.surface},
        {QStringLiteral("@raised"), c.raised},
        {QStringLiteral("@border"), c.border},
        {QStringLiteral("@text"), c.text},
        {QStringLiteral("@muted"), c.muted},
        {QStringLiteral("@warning"), c.warning},
        {QStringLiteral("@error"), c.error},
    };
    sheet.replace(QStringLiteral("@row"), QString::number(rowPadding));
    for (const auto& [name, color] : variables) {
        sheet.replace(name, color.name());
    }
    return sheet;
}

/// Original icons on a 24 x 24 grid, drawn with strokes only.
const QHash<QString, QString>& iconShapes()
{
    static const QHash<QString, QString> shapes{
        {QStringLiteral("search"),
         QStringLiteral("<circle cx='10.5' cy='10.5' r='6.5'/><path d='M15.5 15.5L21 21'/>")},
        {QStringLiteral("sources"),
         QStringLiteral("<circle cx='12' cy='12' r='9'/><path d='M3 12h18M12 3c3 3 3 15 0 18M12 3c-3 3-3 15 0 18'/>")},
        {QStringLiteral("transfers"),
         QStringLiteral("<path d='M8 4v15M4 15l4 4 4-4M16 20V5M12 9l4-4 4 4'/>")},
        {QStringLiteral("library"),
         QStringLiteral("<circle cx='12' cy='12' r='9'/><path d='M12 7v5l3.5 2'/>")},
        {QStringLiteral("settings"),
         QStringLiteral("<path d='M4 6h9M17 6h3M4 12h3M11 12h9M4 18h11M19 18h1'/><circle cx='15' cy='6' r='2'/><circle cx='9' cy='12' r='2'/><circle cx='17' cy='18' r='2'/>")},
        {QStringLiteral("about"),
         QStringLiteral("<circle cx='12' cy='12' r='9'/><path d='M12 11v6M12 7.5v.2'/>")},
        {QStringLiteral("refresh"),
         QStringLiteral("<path d='M20 5v5h-5M19.5 10a8 8 0 1 0 .5 4'/>")},
        {QStringLiteral("add"),
         QStringLiteral("<path d='M12 5v14M5 12h14'/>")},
        {QStringLiteral("remove"),
         QStringLiteral("<path d='M5 7h14M10 7V4h4v3M7 7l1 13h8l1-13'/>")},
        {QStringLiteral("edit"),
         QStringLiteral("<path d='M4 20l1-4L16 5l3 3L8 19zM14 7l3 3'/>")},
        {QStringLiteral("key"),
         QStringLiteral("<circle cx='8' cy='15' r='4'/><path d='M11 12l8-8M16 7l3 3'/>")},
        {QStringLiteral("download"),
         QStringLiteral("<path d='M12 4v11M7.5 10.5L12 15l4.5-4.5M4 20h16'/>")},
        {QStringLiteral("folder"),
         QStringLiteral("<path d='M3 6h6l2 2h10v11H3z'/>")},
        {QStringLiteral("open"),
         QStringLiteral("<path d='M10 5H5v14h14v-5M14 4h6v6M20 4l-9 9'/>")},
        {QStringLiteral("copy"),
         QStringLiteral("<rect x='8' y='8' width='12' height='12' rx='2'/><path d='M16 8V4H4v12h4'/>")},
        {QStringLiteral("star"),
         QStringLiteral("<path d='M12 4l2.5 5.2 5.700.8-4.100 4 1 5.700L12 17l-5.100 2.700 1-5.700-4.100-4 5.700-.8z'/>")},
        {QStringLiteral("back"),
         QStringLiteral("<path d='M15 5l-7 7 7 7'/>")},
        {QStringLiteral("forward"),
         QStringLiteral("<path d='M9 5l7 7-7 7'/>")},
        {QStringLiteral("book"),
         QStringLiteral("<path d='M12 6c-2-1.500-5-2-9-2v14c4 0 7 .5 9 2 2-1.500 5-2 9-2V4c-4 0-7 .5-9 2zM12 6v14'/>")},
        {QStringLiteral("convert"),
         QStringLiteral("<path d='M4 8h14M14 4l4 4-4 4M20 16H6M10 12l-4 4 4 4'/>")},
        {QStringLiteral("pulse"),
         QStringLiteral("<path d='M3 12h4l3-7 4 14 3-7h4'/>")},
        {QStringLiteral("pause"),
         QStringLiteral("<path d='M8 5v14M16 5v14'/>")},
        {QStringLiteral("play"),
         QStringLiteral("<path d='M7 5l12 7-12 7z'/>")},
        {QStringLiteral("network"),
         QStringLiteral("<circle cx='12' cy='5' r='2.500'/><circle cx='5' cy='18' r='2.500'/><circle cx='19' cy='18' r='2.500'/><path d='M10.800 7.300L6.300 15.700M13.200 7.300l4.500 8.400M7.500 18h9'/>")},
        {QStringLiteral("stop"),
         QStringLiteral("<rect x='6' y='6' width='12' height='12' rx='2'/>")},
        {QStringLiteral("filter"),
         QStringLiteral("<path d='M4 5h16l-6 7v6l-4 2v-8z'/>")},
        {QStringLiteral("domain"),
         QStringLiteral("<path d='M12 3l8 3v6c0 4.5-3.2 7.7-8 9-4.8-1.300-8-4.500-8-9V6z'/><path d='M8.500 12l2.500 2.500 4.500-5'/>")},
        {QStringLiteral("assistant"),
         QStringLiteral("<path d='M11 4l1.800 5.200L18 11l-5.200 1.800L11 18l-1.800-5.200L4 11l5.200-1.800zM18.500 15.500l.8 2.200 2.200.8-2.200.8-.8 2.200-.8-2.200-2.200-.8 2.200-.8z'/>")},
        {QStringLiteral("agent"),
         QStringLiteral("<rect x='5' y='8' width='14' height='11' rx='3'/><path d='M12 8V4.500M2.500 12.500v3M21.500 12.500v3M9.500 12.500v1.500M14.500 12.500v1.500'/>")},
        {QStringLiteral("torrent"),
         QStringLiteral("<path d='M6 4v8a6 6 0 0 0 12 0V4h-4v8a2 2 0 0 1-4 0V4zM6 8h4M14 8h4'/>")},
        {QStringLiteral("emule"),
         QStringLiteral("<circle cx='6' cy='6' r='2.500'/><circle cx='18' cy='6' r='2.500'/><circle cx='6' cy='18' r='2.500'/><circle cx='18' cy='18' r='2.500'/><path d='M8.500 6h7M6 8.500v7M18 8.500v7M8.500 18h7M8 8l8 8'/>")},
        {QStringLiteral("onion"),
         QStringLiteral("<path d='M12 3c0 3-8 5-8 11a8 7 0 0 0 16 0c0-6-8-8-8-11zM12 10c-3 2-4 3-4 5a4 4 0 0 0 4 4'/>")},
        {QStringLiteral("i2p"),
         QStringLiteral("<circle cx='12' cy='12' r='9'/><path d='M3 12h18M12 3c3 3 3 15 0 18M12 3c-3 3-3 15 0 18'/><circle cx='12' cy='12' r='2.500'/>")},
        {QStringLiteral("hyphanet"),
         QStringLiteral("<path d='M4 12c3-6 8-6 11-2l5-4v12l-5-4c-3 4-8 4-11-2z'/><path d='M8 11v.1'/>")},
        {QStringLiteral("capsule"),
         QStringLiteral("<path d='M12 3c4 3 5 7 5 11l-5 3-5-3c0-4 1-8 5-11zM7 14l-3 5 5-2M17 14l3 5-5-2'/><circle cx='12' cy='10' r='1.500'/>")},
        {QStringLiteral("traffic"),
         QStringLiteral("<path d='M7 20V5M3 9l4-4 4 4M17 4v15M13 15l4 4 4-4'/>")},
        {QStringLiteral("shield"),
         QStringLiteral("<path d='M12 3l8 3v6c0 4.500-3.200 7.700-8 9-4.800-1.300-8-4.500-8-9V6z'/>")},
        {QStringLiteral("close"),
         QStringLiteral("<path d='M7 7l10 10M17 7L7 17'/>")},
        {QStringLiteral("audio"),
         QStringLiteral("<circle cx='7' cy='17.500' r='2.500'/><circle cx='17' cy='15.500' r='2.500'/><path d='M9.500 17.500V6l10-2v11.500'/>")},
        {QStringLiteral("video"),
         QStringLiteral("<rect x='3' y='5' width='18' height='14' rx='2'/><path d='M10 9l5 3-5 3z'/>")},
        {QStringLiteral("archive"),
         QStringLiteral("<path d='M4 8h16v12H4zM3 4h18v4H3zM10 12h4'/>")},
        {QStringLiteral("application"),
         QStringLiteral("<rect x='3' y='4' width='18' height='16' rx='2'/><path d='M3 9h18M7 6.500v.1M10 6.500v.1'/>")},
        {QStringLiteral("document"),
         QStringLiteral("<path d='M6 3h8l4 4v14H6zM14 3v4h4M9 12h6M9 16h6'/>")},
        {QStringLiteral("warning"),
         QStringLiteral("<path d='M12 4L2.800 20h18.400zM12 10v4.500M12 17v.2'/>")},
    };
    return shapes;
}

/// Renders an icon with the current colors each time it is painted.
class ThemeIconEngine final : public QIconEngine
{
public:
    ThemeIconEngine(QString name, QColor Theme::Colors::*color)
        : m_name(std::move(name)), m_color(color)
    {
    }

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override
    {
        QColor Theme::Colors::*role = m_color;
        if (mode == QIcon::Selected) {
            role = &Theme::Colors::accent;
        } else if (mode == QIcon::Disabled) {
            role = &Theme::Colors::border;
        }
        const QString svg =
            QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' "
                           "fill='none' stroke='%1' stroke-width='1.7' stroke-linecap='round' "
                           "stroke-linejoin='round'>%2</svg>")
                .arg((g_colors.*role).name(), iconShapes().value(m_name));
        QSvgRenderer(svg.toUtf8()).render(painter, rect);
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        if (size.isEmpty()) {
            return {};
        }
        QPixmap pixmap(size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return pixmap;
    }

    QIconEngine* clone() const override { return new ThemeIconEngine(*this); }

private:
    QString m_name;
    QColor Theme::Colors::*m_color;
};

} // namespace

void Theme::apply(QApplication& application, const QString& mode, int textSize, bool compact)
{
    static const bool systemIsDark =
        QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
    g_dark = mode == QLatin1String("dark") || (mode != QLatin1String("light") && systemIsDark);
    static const double normalSize = QApplication::font().pointSizeF();
    QFont font = QApplication::font();
    font.setPointSizeF(normalSize * textSize / 100);
    QApplication::setFont(font);
    g_colors = g_dark ? darkColors() : lightColors();

    QPalette palette;
    palette.setColor(QPalette::Window, g_colors.window);
    palette.setColor(QPalette::WindowText, g_colors.text);
    palette.setColor(QPalette::Base, g_colors.surface);
    palette.setColor(QPalette::AlternateBase, g_colors.window);
    palette.setColor(QPalette::Text, g_colors.text);
    palette.setColor(QPalette::PlaceholderText, g_colors.muted);
    palette.setColor(QPalette::Button, g_colors.raised);
    palette.setColor(QPalette::ButtonText, g_colors.text);
    palette.setColor(QPalette::Highlight, g_colors.accent);
    palette.setColor(QPalette::HighlightedText, g_colors.accentText);
    palette.setColor(QPalette::Link, g_colors.info);
    palette.setColor(QPalette::ToolTipBase, g_colors.surface);
    palette.setColor(QPalette::ToolTipText, g_colors.text);
    palette.setColor(QPalette::Mid, g_colors.border);
    palette.setColor(QPalette::Disabled, QPalette::Text, g_colors.muted);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, g_colors.muted);
    palette.setColor(QPalette::Disabled, QPalette::WindowText, g_colors.muted);
    application.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    application.setPalette(palette);
    application.setStyleSheet(styleSheet(g_colors, compact ? 2 : 7));
}

const Theme::Colors& Theme::colors()
{
    return g_colors;
}

bool Theme::isDark()
{
    return g_dark;
}

QIcon Theme::icon(const QString& name, QColor Colors::*color)
{
    return QIcon(new ThemeIconEngine(name, color));
}

} // namespace mse
