#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace spark3d::kernel {

/// Triangles that share their corners. Seen from outside, the corners run counter-clockwise.
struct Triangles {
    std::vector<Vec3> points;
    std::vector<std::array<std::uint32_t, 3>> corners; // Indices into `points`
};

/// Makes triangles share the corners that lie at the same place, apart from rounding errors, and
/// leaves out triangles that have no area because of that.
[[nodiscard]] Triangles JoinCorners(const Triangles& mesh);

/// Replaces the triangles with fewer and larger ones that follow the same surface as closely as
/// possible. Flat areas and sharp edges stay where they are, and the rims of openings are kept.
/// A closed mesh stays closed. It can keep more than `triangles` when fewer would spoil its shape.
[[nodiscard]] Triangles SimplifyMesh(const Triangles& mesh, std::size_t triangles);

/// Keeps the triangles as they are, in a shape with a single face and no edges. It can be shown,
/// measured, moved, scaled and exported. Everything that needs exact faces has to refuse it.
[[nodiscard]] Result<Shape> MakeMeshShape(const Triangles& mesh);

/// True when any part of the shape is made of triangles only, as MakeMeshShape builds it.
[[nodiscard]] bool IsMesh(const Shape& shape);

/// The triangles of a shape that MakeMeshShape built, at the place where the shape is.
[[nodiscard]] Triangles TrianglesOf(const Shape& mesh);

/// Divides the faces of a body into triangles that stay within `deflection` of them, or 0 for a distance
/// that fits its size. A solid gives a closed mesh. A mesh gives its own triangles.
[[nodiscard]] Result<Triangles> MeshFromShape(const Shape& shape, double deflection = 0.0);

/// The shape without its parts that are triangles only. Null when nothing else is left.
[[nodiscard]] Shape WithoutMeshes(const Shape& shape);

/// Above this many faces, every later command on the solid takes many seconds.
inline constexpr std::size_t kMaxFacesOfMeshSolid = 20000;

/// About how many faces SolidFromMesh would make, found without making them.
[[nodiscard]] std::size_t EstimateFaces(const Triangles& mesh);

/// The faces that a program once cut into the triangles of a mesh.
struct MeshFaces {
    enum class Kind { Plane, Cylinder, Cone, Ball, Ring };
    std::vector<Kind> kinds; // By face
    std::vector<int> of;     // By triangle: its face, or -1 for a triangle without area
};
/// Finds the flat and the round faces, also of a mesh that is not closed. A curved part that is neither
/// stays in many small flat faces.
[[nodiscard]] MeshFaces FindMeshFaces(const Triangles& mesh);

/// What SolidFromMesh added to close a mesh.
struct ClosedGaps {
    int count = 0;
    double largest = 0.0; // The size of the largest gap, from corner to corner of the box around it
};

/// Turns closed triangles into a solid that can be modeled. Triangles that lie in one plane become
/// one face, so flat parts get their real faces back. So do the parts that were cut into facets from
/// cylinders, cones, balls and rings. Other curved parts stay faceted.
/// Fails when the solid would have more than `maxFaces` faces, or when the mesh has gaps. With
/// `closed`, it covers gaps up to a quarter of the size of the mesh and says how many there were.
[[nodiscard]] Result<Shape> SolidFromMesh(const Triangles& mesh, std::size_t maxFaces = kMaxFacesOfMeshSolid,
                                          ClosedGaps* closed = nullptr);

} // namespace spark3d::kernel
