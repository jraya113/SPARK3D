#pragma once

#include "spark3d/ui/desktop/spacemouse_controller.hpp"

class QWidget;

namespace spark3d::ui::desktop {

/// What the user set for the 3D mouse, kept between sessions.
[[nodiscard]] SpaceMouseConfig LoadSpaceMouseConfig();
void SaveSpaceMouseConfig(const SpaceMouseConfig& config);

/// Shows the settings of the 3D mouse. Changes work at once, so that they can be tried, and are kept
/// when the window closes.
void EditSpaceMouseSettings(SpaceMouseController& device, QWidget* parent);

} // namespace spark3d::ui::desktop
