#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/meshing/meshing_types.hpp"
#include "spark3d/meshing/volume_mesh.hpp"

#include <filesystem>

namespace spark3d::meshing {

/// Headless Gmsh C++ API bridge. Zero Qt dependencies.
/// Imports OCCT shapes directly in memory via gmsh::model::occ::importShapesNativePointer,
/// tags named CAD faces as 2D Physical Groups + 3D Volume Group, and exports either:
///  - Quadratic .inp meshes for CalculiX (ccx)
///  - Linear MSH 2.2 ASCII meshes for OpenFOAM (gmshToFoam)
class GmshMesher {
public:
    /// Checks whether the linked Gmsh build supports native OCC pointer import.
    [[nodiscard]] static bool IsAvailable();

    /// Fills a solid with quadratic tetrahedra for a stress or heat analysis. Curved faces keep
    /// their curve when Gmsh can read the shape itself, which needs a Gmsh with Open CASCADE.
    /// Gmsh can only make one mesh at a time, so a second call waits for the first.
    [[nodiscard]] static kernel::Result<VolumeMesh> MeshSolid(
        const kernel::Shape& shape,
        const VolumeMeshOptions& options = {});

    [[nodiscard]] static kernel::Result<MeshStats> MeshShapeToFile(
        const kernel::Shape& shape,
        const std::filesystem::path& outputPath,
        const MeshOptions& options = {});

    /// Generates a quadratic C3D10/C3D20R-compatible CalculiX .inp cantilever beam mesh
    /// directly in pure C++ (useful for fast deterministic smoke tests and CI).
    [[nodiscard]] static kernel::Result<MeshStats> WriteStructuredHexMeshInp(
        double lengthX,
        double widthY,
        double heightZ,
        int nx,
        int ny,
        int nz,
        const std::filesystem::path& outputPath);
};

} // namespace spark3d::meshing
