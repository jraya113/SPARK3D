#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/meshing/volume_mesh.hpp"

#include <array>
#include <functional>
#include <vector>

namespace spark3d::simulation {

/// The elements of a printed part with solid walls around its infill.
///
/// The walls are one layer of flat wedges below the surface. For that, the tetrahedra at the
/// surface move inward. Where the body is too thin for that, as in a narrow rib, the tetrahedra
/// that lie in the walls are solid themselves.
struct PrintMesh {
    /// Corners 0 to 2 on the surface and 3 to 5 below them, then the middles of the edges 0-1,
    /// 1-2, 2-0, 3-4, 4-5, 5-3, 0-3, 1-4 and 2-5.
    using Wedge = std::array<int, 15>;
    /// The nodes and faces of the body stay as they were. New nodes come after them.
    meshing::VolumeMesh mesh;
    std::vector<Wedge> wedges;
    std::vector<double> solid; // For each tetrahedron, the share of it that lies in the walls
};

/// `thickness` gives the thickness of the wall from its direction outward. Where two walls would
/// overlap, they meet in the middle.
[[nodiscard]] PrintMesh MakePrintMesh(
    const meshing::VolumeMesh& body, const std::function<double(const kernel::Vec3& normal)>& thickness);

/// The middle of a tetrahedron.
[[nodiscard]] kernel::Vec3 MiddleOf(const meshing::VolumeMesh& mesh, const meshing::VolumeMesh::Tetrahedron& element);

/// A place in a wedge at which something is added up.
struct WedgePoint {
    std::array<double, 15> shape{};
    std::array<kernel::Vec3, 15> slope{}; // Of each shape along the axes of the model
    double volume = 0.0;                  // That this point stands for. Not positive in a wedge that folds over
};
/// The nine places of CalculiX, three in the plane and three across it.
[[nodiscard]] std::array<WedgePoint, 9> PointsOf(const meshing::VolumeMesh& mesh, const PrintMesh::Wedge& wedge);
/// The place in a wedge with these shares of its corners and this height, from -1 on the surface to 1.
[[nodiscard]] WedgePoint PointAt(
    const meshing::VolumeMesh& mesh, const PrintMesh::Wedge& wedge, const std::array<double, 3>& l, double height);

} // namespace spark3d::simulation
