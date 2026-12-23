#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshing/volume_mesh.hpp"

#include <array>
#include <vector>

namespace spark3d::simulation {

/// A body divided into cubes, with its exact outside.
struct CellBody {
    kernel::Vec3 corner;
    double size = 0.0;          // mm, of a cube
    std::array<int, 3> count{}; // The grid goes one cube further than the body on each side
    std::vector<int> cells;     // The places in the grid with material. X runs fastest
    std::vector<double> filled; // The share of each of these cells that is inside the body
    std::vector<int> cellAt;    // The other way round, or -1
    /// How deep each point is inside the body, in mm, up to the size of a cube. Negative outside. The points are
    /// the corners of cubes with half the size.
    std::vector<float> depth;

    [[nodiscard]] int CellAt(int x, int y, int z) const; // -1 outside the grid
};

/// The middle of the grid is the middle of the body, so that both halves of a symmetric body get the same cells.
[[nodiscard]] CellBody DivideIntoCells(const meshing::VolumeMesh& mesh, double size);

/// The closed surface around the part of the body where `values`, one for each cell, are above the
/// limit. `reach` is the distance in mm over which the values go from 0 to 1.
[[nodiscard]] kernel::Triangles SurfaceAbove(const CellBody& body, const std::vector<double>& values, double limit, double reach);

/// Leaves out loose pieces, but keeps hollow places inside. Also gives the volume in mm3.
[[nodiscard]] kernel::Triangles LargestPiece(const kernel::Triangles& surface, double& volume, bool& hollow);

} // namespace spark3d::simulation
