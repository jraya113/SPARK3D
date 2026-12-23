#pragma once

#include "spark3d/kernel/kernel_types.hpp"


#include <cmath>

// What cooling and ejector pins of molds have in common.
namespace spark3d::kernel::mold {

[[nodiscard]] inline double& At(Vec3& v, int axis) {
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}
[[nodiscard]] inline double At(const Vec3& v, int axis) {
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}

/// 0 for X, 1 for Y, 2 for Z, or -1 for a direction that is not along an axis of the model.
[[nodiscard]] inline int AxisOf(const Vec3& way) {
    for (int axis = 0; axis < 3; ++axis) {
        const double length = std::abs(At(way, axis));
        if (length > 1.0e-9 && std::abs(At(way, (axis + 1) % 3)) + std::abs(At(way, (axis + 2) % 3)) < 1.0e-9 * length) {
            return axis;
        }
    }
    return -1;
}

[[nodiscard]] inline double Distance(const Vec3& a, const Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}

/// a + s b
[[nodiscard]] inline Vec3 Add(const Vec3& a, const Vec3& b, double s = 1.0) {
    return {a.x + s * b.x, a.y + s * b.y, a.z + s * b.z};
}

} // namespace spark3d::kernel::mold
