#pragma once

#include <vector>

namespace spark3d::bim {

/// A place in a plane, in meters
struct Point2 {
    double x = 0.0;
    double y = 0.0;

    bool operator==(const Point2&) const = default;
};
using Loop = std::vector<Point2>;

} // namespace spark3d::bim
