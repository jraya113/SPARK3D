#pragma once

#include "spark3d/kernel/free_surface.hpp"

#include <vector>

namespace spark3d::scan {

/// A place on the border of a region, seen from above.
struct BorderSpot {
    double x = 0.0, y = 0.0;
    int joins = -1; // The neighbor that the surface runs into smoothly there
};

/// Smooth outlines around `loops`, which are the borders of a region. They lie `extend` outside where the region ends
/// at an edge, and `joinReach` outside where it goes on smoothly. `spots` lie close together along the borders, and
/// further ones may continue the smooth parts.
[[nodiscard]] std::vector<std::vector<kernel::FreeBorder>> OutlinesAround(const std::vector<std::vector<kernel::Vec2>>& loops,
                                                                          const std::vector<BorderSpot>& spots, double extend,
                                                                          double joinReach);

} // namespace spark3d::scan
