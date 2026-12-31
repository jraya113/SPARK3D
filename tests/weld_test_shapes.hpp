#pragma once

// Plates, posts and pipes for the tests of welds.

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/weld_beads.hpp"

#include <gtest/gtest.h>

namespace spark3d::weld_tests {

using namespace spark3d::kernel;

inline Shape Box(const Vec3& from, const Vec3& size) {
    const auto made = KernelAdapter::MakeBox(size.x, size.y, size.z, from);
    EXPECT_TRUE(made) << made.error;
    return made.value;
}
inline Shape Rod(double radius, double height, const Axis3& axis = {}) {
    const auto made = KernelAdapter::MakeCylinder(radius, height, axis);
    EXPECT_TRUE(made) << made.error;
    return made.value;
}
inline Shape Combined(const Shape& a, const Shape& b, BooleanOp op) {
    const auto made = KernelAdapter::Boolean(a, b, op);
    EXPECT_TRUE(made) << made.error;
    return made.value;
}
inline double Volume(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    return volume ? volume.value : 0.0;
}

/// The flat face that looks this way and lies furthest there, or the largest round face for a zero vector.
inline WeldFaces Face(const Shape& body, const Vec3& normal) {
    const bool isRound = normal.x == 0.0 && normal.y == 0.0 && normal.z == 0.0;
    int found = -1;
    double most = -1.0e9;
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        const auto along = [&](const Vec3& v) { return v.x * normal.x + v.y * normal.y + v.z * normal.z; };
        const bool fits = isRound ? face.surfaceType == FaceSurfaceType::Cylinder : face.surfaceType == FaceSurfaceType::Plane && along(face.normal) > 0.999;
        const double value = isRound ? face.area : along(face.centroid);
        if (fits && value > most) {
            most = value;
            found = face.index;
        }
    }
    EXPECT_GE(found, 0);
    return {body, {found}};
}

} // namespace spark3d::weld_tests
