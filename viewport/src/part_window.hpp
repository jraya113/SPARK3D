#pragma once

#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <optional>
#include <string>
#include <vector>

namespace spark3d::viewport {

/// A rectangle in the view, between two corners given from its top left corner
struct PartWindow {
    ScreenPoint from;
    ScreenPoint to;
    bool touching = false; // Also takes parts that are only partly inside
};

/// The IDs of the parts inside a window of a view of this size. What `section` cuts away does not count.
[[nodiscard]] std::vector<std::string> PartsInWindow(const ColoredPartList& parts, const CameraState& camera, double width, double height, const PartWindow& window,
                                                     const std::optional<kernel::Plane3>& section);

} // namespace spark3d::viewport
