#pragma once

#include <QColor>
#include <QPalette>
#include <QString>

namespace spark3d::ui::desktop {

/// The colors of the desktop interface.
struct Theme {
    bool dark = false;
    QColor titleBar;     // Row with the quick access buttons
    QColor tabRow;       // Behind the ribbon tabs and the document tabs
    QColor surface;      // Ribbon panels, browser and property panels
    QColor field;        // Text boxes and lists
    QColor border;
    QColor text;
    QColor faintText;
    QColor hover;
    QColor pressed;
    QColor accent;
    QColor accentText;
    QColor error;
    QColor canvasTop;    // Behind the model
    QColor canvasBottom;
    QColor sketchTab;    // Text of the tab that belongs to the open sketch
};

[[nodiscard]] const Theme& LightTheme();
[[nodiscard]] const Theme& DarkTheme();

/// The theme that the interface shows now.
[[nodiscard]] const Theme& CurrentTheme();
void SetCurrentTheme(bool dark);

[[nodiscard]] QPalette PaletteOf(const Theme& theme);
/// Replaces every @name in `style` by a color of the theme.
[[nodiscard]] QString Filled(QString style, const Theme& theme);
/// The style sheet of the workspace.
[[nodiscard]] QString WorkspaceStyle(const Theme& theme);
/// The style sheet of a command panel. Panels carry their own, because they can open outside
/// the workspace.
[[nodiscard]] QString PanelStyle(const Theme& theme);
/// Goes behind PanelStyle where panels are used with a finger: larger rows and buttons.
[[nodiscard]] QString TouchPanelStyle();

} // namespace spark3d::ui::desktop
