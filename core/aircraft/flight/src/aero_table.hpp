#pragma once

#include "spark3d/aircraft/aerodynamics.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

namespace spark3d::aircraft {

/// A value between the analyzed angles.
template <typename Get>
double At(const std::vector<AeroPoint>& points, double angleDeg, Get get) {
    const auto next = std::ranges::lower_bound(points, angleDeg, {}, &AeroPoint::angleDeg);
    if (next == points.begin()) {
        return get(points.front());
    }
    if (next == points.end()) {
        return get(points.back());
    }
    const AeroPoint& a = *std::prev(next);
    return std::lerp(get(a), get(*next), (angleDeg - a.angleDeg) / (next->angleDeg - a.angleDeg));
}

} // namespace spark3d::aircraft
