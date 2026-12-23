#pragma once

#include "spark3d/ui/desktop/spacemouse_controller.hpp"

class QWidget;

namespace spark3d::ui::desktop {

/// Lets the user choose what each button of the 3D mouse does. A pressed button lights up, and runs
/// nothing until the window is closed.
void EditSpaceMouseButtons(SpaceMouseController& device, QWidget* parent);

} // namespace spark3d::ui::desktop
