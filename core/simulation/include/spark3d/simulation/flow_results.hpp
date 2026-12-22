#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/simulation/flow_case.hpp"

#include <array>
#include <filesystem>
#include <vector>

namespace spark3d::simulation {

/// What the whole flow comes to.
struct FlowTotals {
    struct Opening {
        int loadId = 0;
        double flow = 0.0;     // m3/s into the space. Negative where the fluid leaves
        double pressure = 0.0; // Pa, the average over the opening
    };
    kernel::Vec3 pressureForce; // N, with which the fluid pushes on the walls
    kernel::Vec3 frictionForce; // N, with which it drags them along
    std::vector<Opening> openings;
    int iterations = 0;
};

struct FlowResult {
    FlowMesh mesh;
    std::vector<kernel::Vec3> velocity; // m/s, at the nodes
    std::vector<double> pressure;       // Pa compared with the surroundings, at the nodes
    FlowTotals totals;
    double reynolds = 0.0;
    double referenceArea = 0.0; // mm2, of the body seen along the wind
    bool turbulent = false;
    bool settled = false; // The totals no longer changed
};

/// Reads the last results that simpleFoam saved in the folder of the case.
[[nodiscard]] kernel::Result<FlowTotals> ReadFlowTotals(
    const std::filesystem::path& folder, const FlowMesh& mesh, const FlowCase& flow);
/// The same with the values at every node.
[[nodiscard]] kernel::Result<FlowResult> ReadFlow(const std::filesystem::path& folder, FlowMesh mesh, const FlowCase& flow);
/// True when the forces, flows and pressures of two moments are nearly the same.
[[nodiscard]] bool SameTotals(const FlowTotals& a, const FlowTotals& b);

/// Triangles with a value at each corner.
struct ColoredSurface {
    std::vector<kernel::Vec3> points;
    std::vector<std::array<int, 3>> triangles;
    std::vector<double> values;
};

/// Cuts through the fluid. `values` has one value for each node of the mesh.
[[nodiscard]] ColoredSurface SliceFlow(const FlowMesh& mesh, const std::vector<double>& values, const kernel::Plane3& plane);

/// The part of the surface inside the box.
[[nodiscard]] ColoredSurface ClipTo(const ColoredSurface& surface, const kernel::BoundingBox& box);

struct FlowLine {
    std::vector<kernel::Vec3> points;
    std::vector<double> speeds;    // m/s, at the points
    std::vector<double> pressures; // Pa, at the points
};

/// The ways that particles take which start in the fluid at `starts`, forward and backward.
[[nodiscard]] std::vector<FlowLine> FlowLines(const FlowResult& result, const std::vector<kernel::Vec3>& starts);

/// The parts of the lines inside the box. A line that leaves it and comes back becomes two.
[[nodiscard]] std::vector<FlowLine> ClipTo(const std::vector<FlowLine>& lines, const kernel::BoundingBox& box);

/// Places from which lines show the flow well: spread over the openings where the fluid comes in,
/// or in front of the body.
[[nodiscard]] std::vector<kernel::Vec3> LineStarts(const FlowResult& result, int count);

} // namespace spark3d::simulation
