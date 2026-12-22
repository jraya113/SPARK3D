#pragma once

#include "spark3d/viewport/viewport_types.hpp"

#include <optional>

namespace spark3d::viewport {

/// A place in a view, measured from its top left corner.
struct ScreenPoint {
    double x = 0.0;
    double y = 0.0;
};

/// The directions of a camera in the model, each of length 1.
struct CameraAxes {
    kernel::Vec3 right{};
    kernel::Vec3 up{};
    kernel::Vec3 forward{};
};

[[nodiscard]] CameraAxes AxesOf(const CameraState& camera);

/// Where a point of the model shows up in a view of this size. Empty when it is behind the camera.
[[nodiscard]] std::optional<ScreenPoint> ProjectToScreen(
    const CameraState& camera, double width, double height, const kernel::Vec3& point);

/// How much of the model one unit of the screen covers at the depth of `point`. Zero when the
/// point is behind the camera.
[[nodiscard]] double ModelPerPixel(const CameraState& camera, double height, const kernel::Vec3& point);

/// The camera turned to look straight at `plane`, with `visibleHeight` of the model in view.
[[nodiscard]] CameraState LookAt(
    const CameraState& camera, const kernel::Plane3& plane, double visibleHeight);

} // namespace spark3d::viewport
