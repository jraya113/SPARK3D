#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// Where two bodies face each other with a thin gap, such as a layer of glue.
struct BondedArea {
    double area = 0.0;      // mm2, on the first body
    double gap = 0.0;       // The mean distance there
};

/// How much of the faces `faces` of `body` lies within `mostGap` of `other`. Exact between flat faces, and
/// within about a percent for others. An area of 0 when they are further apart.
[[nodiscard]] Result<BondedArea> FindBondedArea(const Shape& body, const std::vector<int>& faces, const Shape& other, double mostGap);

} // namespace spark3d::kernel
