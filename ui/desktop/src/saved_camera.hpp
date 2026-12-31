#pragma once

#include "spark3d/document/presentation_file.hpp"
#include "spark3d/viewport/viewport_types.hpp"

namespace spark3d::ui::desktop {

[[nodiscard]] inline document::PresentationCamera ToSaved(const viewport::CameraState& c) {
    return {c.position, c.focalPoint, c.viewUp, c.parallelScale, c.viewAngle, c.parallelProjection, {}};
}

[[nodiscard]] inline viewport::CameraState FromSaved(const document::PresentationCamera& c) {
    return {c.position, c.focalPoint, c.viewUp, c.parallelScale, c.viewAngle, c.parallelProjection};
}

} // namespace spark3d::ui::desktop
