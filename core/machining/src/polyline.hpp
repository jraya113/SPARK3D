#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::machining {

using Points = std::vector<kernel::Vec3>;

/// Leaves out points that are closer than this to the way without them
[[nodiscard]] Points Simplified(const Points& points, double tolerance);

/// The closed line, from its point nearest to `start`. Its last point is its first one.
[[nodiscard]] Points StartingNear(const Points& loop, const kernel::Vec3& start);

} // namespace spark3d::machining
