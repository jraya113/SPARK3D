#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// Axis, radius and length of a cylindrical face. The axis starts at one end of the face.
struct CylinderFace {
    Axis3 axis{};
    double radius = 0.0;
    double length = 0.0;
};

[[nodiscard]] Result<Shape> TranslateShape(const Shape& shape, const Vec3& offset);

[[nodiscard]] Result<Shape> RotateShape(const Shape& shape, const Axis3& axis, double angleDegrees);

[[nodiscard]] Result<Shape> ScaleShape(const Shape& shape, const Vec3& center, double factor);

/// Moves a shape modeled around the world origin onto `frame`: world Z becomes the frame's normal
/// and world X its xDir.
[[nodiscard]] Result<Shape> PlaceOnFrame(const Shape& shape, const Plane3& frame);

/// Unites every solid in `shapes`. Overlapping or touching solids become one, separate ones stay
/// separate, so the volume of the result never counts shared space twice.
[[nodiscard]] Result<Shape> UniteSolids(const std::vector<Shape>& shapes);

/// Groups shapes without changing them, so overlapping solids stay separate.
[[nodiscard]] Result<Shape> MakeCompound(const std::vector<Shape>& shapes);

/// The closed outer edge loop of a face, without the loops of its holes.
[[nodiscard]] Result<Shape> OuterBoundary(const Shape& face);

/// Indices of the edges around a face, holes included.
[[nodiscard]] std::vector<int> EdgesOfFace(const Shape& shape, int faceIndex);

/// What two steps in a row did.
[[nodiscard]] TopologyHistory JoinHistories(const TopologyHistory& first, const TopologyHistory& second);

/// True when the edge starts and ends at the same point, like the rim of a hole.
[[nodiscard]] bool IsClosedEdge(const Shape& edge);

[[nodiscard]] Result<CylinderFace> DescribeCylinderFace(const Shape& shape, int faceIndex);

/// Number of groups of faces that share edges. A single connected sheet or solid has one.
[[nodiscard]] int CountConnectedParts(const Shape& shape);

} // namespace spark3d::kernel
