#pragma once

// Short names for the steps that most parts of the library are made of. All lengths are in mm.
#include "part_shapes.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <utility>
#include <vector>

namespace spark3d::generators::parts {

inline Made Fused(const Made& a, const Made& b) {
    return Combine(a, b, kernel::BooleanOp::Fuse);
}
inline Made Without(const Made& a, const Made& b) {
    return Combine(a, b, kernel::BooleanOp::Cut);
}
inline Made Block(const kernel::Vec3& from, const kernel::Vec3& to) {
    return kernel::KernelAdapter::MakeBox(to.x - from.x, to.y - from.y, to.z - from.z, from);
}
/// An upright cylinder.
inline Made Rod(double diameter, double from, double to, const kernel::Vec2& at = {}) {
    return kernel::KernelAdapter::MakeCylinder(0.5 * diameter, to - from, {{at.u, at.v, from}, {0.0, 0.0, 1.0}});
}
/// A cylinder of the given length in any direction, which has the length 1.
inline Made RodAlong(double diameter, const kernel::Vec3& from, const kernel::Vec3& direction, double length) {
    return kernel::KernelAdapter::MakeCylinder(0.5 * diameter, length, {from, direction});
}
/// A flat outline that goes up from Z = `from`.
inline Made Raised(const std::vector<kernel::Vec2>& corners, double from, double to) {
    const auto face = kernel::KernelAdapter::MakePolygonFace(corners, {{0.0, 0.0, from}, {0, 0, 1}, {1, 0, 0}});
    return face ? kernel::KernelAdapter::Extrude(face.value, {0, 0, 1}, to - from) : face;
}
/// An outline in the X-Z plane that runs along Y from -half to half.
inline Made AcrossY(const std::vector<kernel::Vec2>& corners, double half) {
    // With this normal, the plane has its X axis along X and its Y axis along Z.
    const auto face = kernel::KernelAdapter::MakePolygonFace(corners, {{0.0, half, 0.0}, {0, -1, 0}, {1, 0, 0}});
    return face ? kernel::KernelAdapter::Extrude(face.value, {0, -1, 0}, 2.0 * half) : face;
}
/// Several solids that stay apart, as one shape.
inline Made Together(const std::vector<Made>& parts) {
    std::vector<kernel::Shape> all;
    for (const auto& part : parts) {
        if (!part) {
            return part;
        }
        all.push_back(part.value);
    }
    return kernel::MakeCompound(all);
}
/// Upright holes right through a part that is less than 1 m high.
inline Made Drilled(const Made& part, const std::vector<kernel::Vec2>& at, double diameter) {
    std::vector<Made> tools;
    for (const auto& p : at) {
        tools.push_back(Rod(diameter, -500.0, 500.0, p));
    }
    return at.empty() ? part : Without(part, Together(tools));
}

} // namespace spark3d::generators::parts
