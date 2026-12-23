#pragma once

#include "vectors.hpp"

#include <vector>

namespace spark3d::connect {

/// The middle line of an arm.
struct Course {
    std::vector<Vec3> points;
    std::vector<double> lengths; // From the start
    [[nodiscard]] double Total() const { return lengths.back(); }
    [[nodiscard]] Vec3 At(double length) const;
    [[nodiscard]] Vec3 Direction(double length) const;
};

/// Straight lines from corner to corner, with an arc at each corner in between that takes `cuts[i]` from
/// both lines at corner `i`. An arc bends less than any other curve that takes as much.
[[nodiscard]] Course MakeCourse(const std::vector<Vec3>& corners, const std::vector<double>& cuts);

} // namespace spark3d::connect
