#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <vector>

namespace spark3d::kernel {

/// Start, two handles and end of a cubic Bezier curve.
using CubicCurve = std::array<Vec3, 4>;

/// A pipe around a smooth way. Each stretch is a chain of curves that follow each other with the same
/// curvature. From one stretch to the next only the direction has to go on. `inner` can be 0.
[[nodiscard]] Result<Shape> SweepTube(
    const std::vector<std::vector<CubicCurve>>& stretches, double outer, double inner);

} // namespace spark3d::kernel
