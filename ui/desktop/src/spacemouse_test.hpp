#pragma once

#include "spark3d/ui/desktop/spacemouse_controller.hpp"

class QWidget;

namespace spark3d::ui::desktop {

/// Opens a window that shows how the cap is held, how a part moves with the settings, and which
/// buttons are pressed. The view and the commands of the buttons rest until it is closed.
void TestSpaceMouse(SpaceMouseController& device, QWidget* parent);

} // namespace spark3d::ui::desktop
