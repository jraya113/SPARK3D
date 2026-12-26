#pragma once

#include <QPoint>
#include <QRect>
#include <QString>

#include <functional>
#include <optional>

class QMainWindow;
class QMenu;
class QWidget;

namespace spark3d::ui::desktop {

/// Where the panels of the commands open.
enum class PanelPlace {
    OverModel, // Over the 3D view, at its left edge
    Left,      // In a column of its own beside the 3D view
    Right,
    Window     // In a window of its own, which can lie on another monitor
};

[[nodiscard]] PanelPlace SavedPanelPlace();
void SavePanelPlace(PanelPlace place);

/// Where the window with the panel was last, if a monitor still shows that place.
[[nodiscard]] std::optional<QPoint> SavedPanelPosition();
void SavePanelPosition(const QPoint& position);

/// Shows the column for docked panels at the side that is saved, or hides it when panels open elsewhere or `room` is
/// false. The column stays between two commands, so that the 3D view does not change its size with each of them.
void ShowPanelColumn(QMainWindow& window, bool room);
/// The area for the panel in that column, or null while there is no column.
[[nodiscard]] QWidget* PanelColumn(const QMainWindow& window);

/// A menu with the four places. `choose` gets the one that the user picks, once it is saved.
[[nodiscard]] QMenu* MakePanelPlaceMenu(QWidget* parent, std::function<void(PanelPlace)> choose);

} // namespace spark3d::ui::desktop
