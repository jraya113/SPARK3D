#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/unwrap.hpp"

#include <vector>

namespace spark3d::kernel {

/// The faces of `surface` in groups that hang together, each group as the indices of its faces.
[[nodiscard]] std::vector<std::vector<int>> ConnectedFaces(const Shape& surface);

/// A layer of cloth or tape on a curved surface, laid out flat to cut it from the roll.
struct PlyPattern {
    Unwrapped flat; // In the XY plane, seen from outside. The fibers run along X
    Vec3 at;        // A point on the surface where `fiber` holds
    Vec3 fiber;     // Which way the fibers run there
    /// The edges to cut, each as points in the XY plane
    std::vector<std::vector<Vec2>> outline;
};

/// Lays the faces `group` of `surface` out flat. `zero` is the direction of 0 degrees, seen along the
/// surface, and `degrees` turns the fibers counterclockwise from there, seen from outside.
[[nodiscard]] Result<PlyPattern> FlattenPly(const Shape& surface, const std::vector<int>& group, const Vec3& zero, double degrees);

} // namespace spark3d::kernel
