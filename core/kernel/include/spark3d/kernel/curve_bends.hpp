#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// How a smooth piece of a curve bends along its way.
struct BendRun {
    std::vector<Vec3> points;
    std::vector<Vec3> toward;  // The side to which the curve bends, one long. Zero where it is straight
    std::vector<double> bends; // 1/mm, one over the radius
};

/// Follows the chosen edges of a shape, or all of them when none are chosen. A curve whose bend can
/// jump somewhere starts a new run there, so that the jump shows. `count` points lie on each edge.
[[nodiscard]] Result<std::vector<BendRun>> FollowBends(const Shape& shape, const std::vector<int>& edges, int count);

} // namespace spark3d::kernel
