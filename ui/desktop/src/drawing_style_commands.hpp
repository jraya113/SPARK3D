#pragma once

#include <QObject>

class QMenu;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// The styles and the layers of a drawing.
class DrawingStyleCommands final : public QObject {
    Q_OBJECT

public:
    explicit DrawingStyleCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    /// How dimensions and texts look, under names of their own.
    void OnDrawingStyles();
    /// Colors and widths of the lines. With an item, it starts with a new layer for it.
    void OnDrawingLayers(int item = 0);
    /// Lets the user choose a layer and a style in the menu of an item.
    void AddLookMenus(QMenu& menu, int id);

private:
    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
