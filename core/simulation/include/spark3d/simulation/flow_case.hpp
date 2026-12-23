#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/meshing/meshing_types.hpp"
#include "spark3d/meshing/volume_mesh.hpp"
#include "spark3d/simulation/flow_space.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::simulation {

/// The fluid divided into cells: tetrahedra, with thin prisms along the walls, where the speed
/// changes fastest.
struct FlowMesh {
    struct Patch {
        FlowBoundary kind = FlowBoundary::Wall;
        int loadId = 0;
        std::string name;                           // In the case files
        std::vector<std::array<int, 3>> triangles;  // Counter-clockwise when seen from outside the fluid
        double size = 0.0;                          // mm2
        std::size_t firstFace = 0;                  // In `faces`
        std::size_t faceCount = 0;
    };
    /// A face between two cells, or of a cell and the boundary, with 3 or 4 corners.
    struct Face {
        std::array<int, 4> nodes{-1, -1, -1, -1};
        int owner = -1;
        int neighbour = -1; // -1 at the boundary
    };

    std::vector<kernel::Vec3> nodes; // mm
    std::vector<Face> faces;         // Those between cells come first, then patch by patch
    std::vector<Patch> patches;
    std::size_t cellCount = 0;
    /// The same space as tetrahedra only, to look up values in it, with the cell each one lies in.
    std::vector<std::array<int, 4>> tetrahedra;
    std::vector<int> cellOf;
    std::size_t layers = 0; // Prisms on top of each other at the walls
};

/// Prisms along the walls.
struct FlowLayers {
    int count = 5;          // 0 leaves them out
    double growth = 1.4;    // Each one is thicker than the one closer to the wall
    double thickness = 0.5; // Of all together, compared with the size of the triangles on the wall
};

[[nodiscard]] kernel::Result<FlowMesh> BuildFlowMesh(
    const meshing::VolumeMesh& mesh, const FlowSpace& space, const FlowLayers& layers = {});

/// How large the elements may be around a body in the wind: `elementSize` on its walls, or one
/// that suits the body when that is 0. A narrow face, such as the edge of a fin or of a plate, gets
/// elements that fit across it. From the walls the elements grow, more slowly behind the body.
[[nodiscard]] meshing::VolumeMeshOptions SizesAround(const FlowSpace& space, const kernel::Vec3& wind, double elementSize);

/// Fills the space with cells of these sizes. Where that fails it tries again with smaller ones,
/// so it can take three times as long.
[[nodiscard]] kernel::Result<FlowMesh> MeshFlow(const FlowSpace& space, const meshing::VolumeMeshOptions& sizes);

/// What happens at an opening. Exactly one of the two is used.
struct FlowCondition {
    int loadId = 0;
    bool isPressure = false;
    double speed = 0.0;    // m/s into the space. Negative takes fluid out
    double pressure = 0.0; // Pa, compared with the surroundings
};

struct FlowCase {
    double density = 1.2;       // kg/m3
    double viscosity = 1.8e-5;  // Pa s
    kernel::Vec3 wind;          // m/s, around a body
    std::vector<FlowCondition> openings;
    bool turbulent = false;
    double referenceSpeed = 1.0; // m/s
    double referenceSize = 1.0;  // mm, of the eddies
    double intensity = 0.05;     // Of the turbulence that comes in, compared with the speed
    int iterations = 1000;
};

/// simpleFoam saves its results after this many iterations each.
inline constexpr int kFlowInterval = 50;

/// Writes every file that simpleFoam needs into an empty folder. The case holds nothing but
/// numbers and fixed words, so it cannot run any other code.
[[nodiscard]] bool WriteFlowCase(const std::filesystem::path& folder, const FlowMesh& mesh, const FlowCase& flow);

} // namespace spark3d::simulation
