#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <optional>
#include <vector>

namespace spark3d::document {

/// An edge beside a hole, and how far the hole is to be from it.
struct EdgeDistance {
    kernel::EdgeInfo edge;
    double distance = 0.0; // Not used for a round edge
};

/// Where a hole on the flat face `face` starts. `start` lies on the face, and the edges move it: a
/// round edge to its center, a straight one to its distance, on the side where `start` is.
[[nodiscard]] kernel::Result<kernel::Vec3> PlaceHole(const kernel::Plane3& face, const kernel::Vec3& start, const std::vector<EdgeDistance>& edges);

/// The direction from a straight edge to `at`, along the face and square to the edge. Nothing for any
/// other edge.
[[nodiscard]] std::optional<kernel::Vec3> AwayFromEdge(const kernel::Plane3& face, const kernel::Vec3& at, const kernel::EdgeInfo& edge);

/// The plane that touches the outside of a round face, `angleDeg` around its axis, with its origin at half the length of the
/// face and its X along the axis. Fails for a face that is not round, and inside a hole.
[[nodiscard]] kernel::Result<kernel::Plane3> PlaneOnRoundFace(const kernel::Shape& body, int face, double angleDeg);
/// The angle at which that plane touches the face beside `at`.
[[nodiscard]] kernel::Result<double> AngleOnRoundFace(const kernel::Shape& body, int face, const kernel::Vec3& at);

} // namespace spark3d::document
