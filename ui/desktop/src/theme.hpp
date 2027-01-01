#pragma once

#include <QColor>
#include <QPalette>
#include <QString>

namespace spark3d::ui::desktop {

/// The themes to choose from. Navy is a dark theme in the blue of old blueprints.
enum class ThemeName { Light,
                       Dark,
                       Navy };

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
    QColor sketchFree;   // Lines of a sketch that can still move
    QColor sketchPoint;  // Points of a sketch that can still move
    QColor sketchHeld;   // What constraints and dimensions hold in place
    QColor sketchOutside; // Lines and datums that come from outside the sketch
    double freeWidth = 2.0; // Of the lines that can still move. The held ones are always 2 wide
    QColor sketchInModel; // Finished sketches in the 3D view
    QColor desk;         // Around the paper of a drawing
    QColor cubeShade;    // The view cube, from its darkest side to its brightest
    QColor cubeLight;
    QColor compass;
};

[[nodiscard]] const Theme& LightTheme();
[[nodiscard]] const Theme& DarkTheme();
[[nodiscard]] const Theme& NavyTheme();

/// The theme that the interface shows now.
[[nodiscard]] const Theme& CurrentTheme();
void SetCurrentTheme(ThemeName name);
/// Gives the theme to the whole program: its colors, its icons and the windows that open from now on.
void UseTheme(ThemeName name);

/// The theme that was chosen last. Spark Designer and Spark Vault share the choice.
[[nodiscard]] ThemeName RememberedTheme();
void RememberTheme(ThemeName name);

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
