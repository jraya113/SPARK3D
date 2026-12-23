#pragma once

#include "spark3d/ui/desktop/spacemouse_controller.hpp"

class QWidget;

namespace spark3d::ui::desktop {

/// What the user set for the 3D mouse, kept between sessions. The buttons keep their defaults.
[[nodiscard]] SpaceMouseConfig LoadSpaceMouseConfig();
void SaveSpaceMouseConfig(const SpaceMouseConfig& config);

/// Shows the settings of the 3D mouse, and what the device reports while its cap is moved. Changes
/// work at once, so that they can be tried. False when the user cancelled them.
bool EditSpaceMouseSettings(SpaceMouseController& device, QWidget* parent);

} // namespace spark3d::ui::desktop
