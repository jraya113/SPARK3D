#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <optional>
#include <vector>

namespace spark3d::kernel {

/// Axis, radius and length of a cylindrical face. The axis starts at one end of the face.
struct CylinderFace {
    Axis3 axis{};
    double radius = 0.0;
    double length = 0.0;
};

/// True for the wall of a hole, and false for a shaft or a face that is not round.
[[nodiscard]] bool IsHoleWall(const Shape& shape, int faceIndex);

[[nodiscard]] Result<Shape> TranslateShape(const Shape& shape, const Vec3& offset);

[[nodiscard]] Result<Shape> RotateShape(const Shape& shape, const Axis3& axis, double angleDegrees);

[[nodiscard]] Result<Shape> ScaleShape(const Shape& shape, const Vec3& center, double factor);

/// Moves a shape modeled around the world origin onto `frame`: world Z becomes the frame's normal
/// and world X its xDir.
[[nodiscard]] Result<Shape> PlaceOnFrame(const Shape& shape, const Plane3& frame);

/// The same, for a part that is there many times. The copy remembers its original, so that measuring its
/// faces, its volume and its size takes next to no time, and so that the 3D view can share its triangles.
[[nodiscard]] Result<Shape> PlaceCopy(const Shape& shape, const Plane3& frame);

struct CopyToPlace {
    Shape shape;
    Plane3 place{};
};
/// Many copies at once, on all processors.
[[nodiscard]] std::vector<Result<Shape>> PlaceCopies(const std::vector<CopyToPlace>& wanted);

/// Where the origin and the axes of the model go when `shape` moves to where `copy` is. Empty unless PlaceCopy made
/// `copy` from this shape, or both of them from the same one, and nothing has changed them since.
[[nodiscard]] std::optional<Plane3> WayToCopy(const Shape& shape, const Shape& copy);

/// Where the origin and two axes of the model go. Y goes the other way when it is mirrored.
struct WayToLike {
    Plane3 place{};
    bool mirrored = false;
};
/// The same for a copy that does not know its original, such as the opposite hand. Compares the edges, one by one in their
/// order. Empty when one of them does not fit, and for a shape without enough edges.
[[nodiscard]] std::optional<WayToLike> WayToLikeShape(const Shape& shape, const Shape& copy);

/// Unites every solid in `shapes`. Overlapping or touching solids become one, separate ones stay
/// separate, so the volume of the result never counts shared space twice.
[[nodiscard]] Result<Shape> UniteSolids(const std::vector<Shape>& shapes);

/// Every solid of the shape on its own. A mirrored or repeated body can hold several.
[[nodiscard]] std::vector<Shape> SolidsIn(const Shape& shape);

/// Groups shapes without changing them, so overlapping solids stay separate.
[[nodiscard]] Result<Shape> MakeCompound(const std::vector<Shape>& shapes);

/// The closed outer edge loop of a face, without the loops of its holes.
[[nodiscard]] Result<Shape> OuterBoundary(const Shape& face);

/// The flat face inside the outer edge loop of a flat face, moved outwards by `margin` on all sides.
/// A negative margin makes it smaller. Sharp corners stay sharp.
[[nodiscard]] Result<Shape> FillFace(const Shape& face, double margin = 0.0);

/// The solid in `shape` with the largest volume.
[[nodiscard]] Result<Shape> LargestSolid(const Shape& shape);

/// Indices of the edges around a face, holes included.
[[nodiscard]] std::vector<int> EdgesOfFace(const Shape& shape, int faceIndex);
/// True for the line along which a round face closes on itself. It is no edge that anyone sees.
[[nodiscard]] bool IsSeam(const Shape& shape, int faceIndex, int edgeIndex);

/// What two steps in a row did.
[[nodiscard]] TopologyHistory JoinHistories(const TopologyHistory& first, const TopologyHistory& second);

/// True when the edge starts and ends at the same point, like the rim of a hole.
[[nodiscard]] bool IsClosedEdge(const Shape& edge);

[[nodiscard]] Result<CylinderFace> DescribeCylinderFace(const Shape& shape, int faceIndex);
/// How far the wall of a cone leans away from its axis, in degrees.
[[nodiscard]] Result<double> DescribeConeLean(const Shape& shape, int faceIndex);

/// Number of groups of faces that share edges. A single connected sheet or solid has one.
[[nodiscard]] int CountConnectedParts(const Shape& shape);

} // namespace spark3d::kernel
