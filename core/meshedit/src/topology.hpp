#pragma once

#include "spark3d/kernel/mesh_shape.hpp"

#include <cstdint>
#include <vector>

namespace spark3d::meshedit {

/// One side of a triangle. Sides that share an edge follow each other in SidesOf.
struct Side {
    std::uint64_t key = 0; // Of the edge, see EdgeKey
    std::uint32_t triangle = 0;
    std::uint32_t from = 0, to = 0;
};
[[nodiscard]] std::vector<Side> SidesOf(const kernel::Triangles& mesh);

/// The rims of the openings, in the direction in which their triangles run along them.
[[nodiscard]] std::vector<std::vector<std::uint32_t>> OpeningsOf(const kernel::Triangles& mesh);

/// Which piece each triangle belongs to, and how many there are.
struct Pieces {
    std::vector<int> of;
    int count = 0;
};
[[nodiscard]] Pieces PiecesOf(const kernel::Triangles& mesh);

/// Leaves out the points that no triangle uses.
[[nodiscard]] kernel::Triangles WithoutLoosePoints(const kernel::Triangles& mesh);

/// The mean length of the sides.
[[nodiscard]] double MeanSide(const kernel::Triangles& mesh);
/// The diagonal of the box around the points.
[[nodiscard]] double SizeOf(const kernel::Triangles& mesh);

/// Joins corners at the same place, unless there is nothing left then.
[[nodiscard]] kernel::Result<kernel::Triangles> Ready(const kernel::Triangles& mesh);

/// Triangles that cover a rim, with no new points. They face the same way as those around the rim.
[[nodiscard]] std::vector<std::array<std::uint32_t, 3>> Cover(const std::vector<kernel::Vec3>& points,
                                                               const std::vector<std::uint32_t>& rim);

struct RemeshOptions {
    double length = 1.0;
    int passes = 8;
    bool keepEdges = true;
    bool keepRims = false; // Rims keep their very points
    bool follow = true;    // Every point goes back to the old surface
};
[[nodiscard]] kernel::Triangles Remesh(const kernel::Triangles& mesh, const RemeshOptions& options);

/// Moves the points that are not `fixed` so that the surface runs on smoothly from the fixed part.
void Fair(kernel::Triangles& mesh, const std::vector<bool>& fixed);

/// Sharp edges and rims, by EdgeKey, sorted.
[[nodiscard]] std::vector<std::uint64_t> SharpEdges(const kernel::Triangles& mesh, bool sharp);

} // namespace spark3d::meshedit
