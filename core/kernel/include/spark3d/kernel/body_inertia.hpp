#pragma once

#include "spark3d/kernel/kernel_types.hpp"

namespace spark3d::kernel {

/// How a solid resists turning, for a density of 1. In mm.
struct BodyInertia {
    double volume = 0.0;
    Vec3 center{};
    // Around the axes through the center, in mm⁵
    double xx = 0.0;
    double yy = 0.0;
    double zz = 0.0;
    double xy = 0.0; // As in the matrix of inertia, so with its minus sign
    double xz = 0.0;
    double yz = 0.0;
};

/// Fails for a shape that is not closed.
[[nodiscard]] Result<BodyInertia> InertiaOf(const Shape& shape);

} // namespace spark3d::kernel
