#pragma once

#include "spark3d/viewport/viewport_types.hpp"
#include "theme.hpp"

namespace spark3d::ui::desktop {

/// The colors of a theme that the 3D view draws sketches, planes and axes with.
[[nodiscard]] inline viewport::SceneInks InksOf(const Theme& theme) {
    const auto ink = [](const QColor& color) { return viewport::SceneInks::Ink{color.redF(), color.greenF(), color.blueF()}; };
    viewport::SceneInks inks;
    inks.sketch = ink(theme.sketchInModel);
    inks.drawing = ink(theme.drawnInModel);
    inks.chosen = ink(theme.chosenDatum);
    inks.axisX = ink(theme.axisX);
    inks.axisY = ink(theme.axisY);
    inks.axisZ = ink(theme.axisZ);
    inks.cornerZ = ink(theme.cornerZ);
    if (theme.dark) { // Clear on the dark background, and still on a light part
        inks.annotation = {0.30, 0.58, 0.95};
    }
    return inks;
}

} // namespace spark3d::ui::desktop
