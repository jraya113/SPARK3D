#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/meshing/volume_mesh.hpp"
#include "spark3d/simulation/cooling.hpp"
#include "spark3d/simulation/fatigue.hpp"
#include "spark3d/simulation/flow_results.hpp"
#include "spark3d/simulation/study.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::simulation {

/// XX, YY, ZZ, XY, YZ and ZX, in MPa.
using Stress = std::array<double, 6>;

/// The values at every node, for one load case, one vibration or one way to buckle.
/// A field that was not computed is empty.
struct ResultStep {
    double value = 0.0; // Frequency in Hz, the factor by which the loads can grow, or the time in ms since an impact began
    std::vector<kernel::Vec3> displacement; // mm. Vibration and buckling have no real size
    std::vector<Stress> stress;
    // Of a printed part: how much of the strength is used along the layers and between them. 1 breaks
    std::vector<double> use;
    std::vector<double> layerUse;
    std::vector<double> stretch;            // The share by which the material stretched for good, when it can yield
    std::vector<kernel::Vec3> force;        // N, at the nodes
    std::vector<double> temperature;        // Celsius
    std::vector<kernel::Vec3> heatFlux;     // W/m2
};

/// Reads a CalculiX result file for a mesh with this many nodes.
[[nodiscard]] kernel::Result<std::vector<ResultStep>> ReadFrd(
    const std::filesystem::path& file, std::size_t nodeCount);

[[nodiscard]] double VonMises(const Stress& s);
/// From the largest to the smallest.
[[nodiscard]] std::array<double, 3> PrincipalStresses(const Stress& s);

enum class Quantity {
    VonMises,
    MaxPrincipal, // Highest tension
    MinPrincipal, // Highest compression
    Displacement,
    DisplacementX,
    DisplacementY,
    DisplacementZ,
    Safety,    // Yield strength divided by the von Mises stress, at most kMaxSafety
    Stretch,   // For good, in percent
    LayerLoad, // Of a printed part: how much of the strength between the layers is used
    Temperature,
    HeatFlux,
    FlowSpeed,
    FlowPressure,
    AirTemperature,
    Life,           // Powers of ten: 6 is a million cycles
    FatigueReserve, // By how much the loads can grow so that the part lasts for the wanted cycles
};
inline constexpr double kMaxSafety = 15.0;

[[nodiscard]] const char* TitleOf(Quantity quantity);
/// In UTF-8. Empty for the safety factor. The displacements of vibration and buckling have no unit.
[[nodiscard]] const char* UnitOf(Quantity quantity);

/// The nodes, elements and faces of the mesh that belong to one body of the study.
struct MeshPart {
    struct Range {
        std::size_t begin = 0;
        std::size_t end = 0; // One past the last
    };
    std::string bodyId;
    std::string name; // For the user
    Range nodes;
    Range elements;
    Range faces;
};

/// The force that passes from one part to another where they touch.
struct ContactForce {
    std::array<std::string, 2> bodyIds;
    ContactKind kind = ContactKind::Glued;
    kernel::Vec3 force; // N, with which the second one pushes or pulls the first one
    // Only for parts that are touching on faces that are about flat
    bool flat = false;
    double pressed = 0.0;  // N, across the faces. 0 when the parts have come apart
    double sideways = 0.0; // N, along the faces
    double friction = 0.0; // The friction that the study has there
};

/// What a weld carries, and how much of its strength that uses.
struct WeldForce {
    std::string bodyId;
    kernel::Vec3 force;    // N, from the first part to the second one through the whole weld
    double length = 0.0;   // mm
    // At the place where it is used most. 0 when the shape of the weld is not known
    kernel::Vec3 at;
    double throat = 0.0;   // mm
    double across = 0.0;   // MPa on the throat: at right angles to it,
    double upward = 0.0;   // in it and across the weld,
    double along = 0.0;    // and in it along the weld
    double stress = 0.0;   // MPa, that counts for the standard
    double allowed = 0.0;  // MPa. 0 when the strength of the material is not known
    double use = 0.0;      // The share of the strength that is used. 1 is all of it
    double spotUse = 0.0;  // The same for the short piece that carries most, before the weld gives way there
    bool isWhole = false;  // It goes through the whole part, so the part is what counts
    std::vector<std::string> notes;
};

/// A bolt with a preload, after all loads are on.
struct BoltForce {
    int loadId = 0;
    double preload = 0.0; // N
    double force = 0.0;   // N, that pulls in its shank
};

struct Reaction {
    int supportId = 0;
    kernel::Vec3 force; // N, with which the support holds the part
};

/// How hot a heat spot gets, or a part with a heat source in a cooling study.
struct SpotTemperature {
    int loadId = 0;
    double celsius = 0.0; // The highest in the spot
};

/// What happens to a part on the print bed.
struct WarpResult {
    double lift = 0.0;          // mm, by how much the side that was on the bed is not flat
    double strongestPull = 0.0; // MPa, with which the part pulls on the bed. At most the grip of the bed
    double loose = 0.0;         // The share of that side that comes off the bed during the print
};

/// What happens in an impact.
struct ImpactResult {
    double force = 0.0;    // N, the highest with which the parts hit the floor or each other
    double atMs = 0.0;     // When that is
    double lastsMs = 0.0;  // From the first to the last touch
    double calculatedMs = 0.0;
    bool finished = true;  // The parts were apart again, or the time that the user asked for is over
    double highestG = 0.0; // The highest braking of the moving parts as a whole, in multiples of 9.81 m/s2
    double energyBefore = 0.0; // J, of the movement
    double energyAfter = 0.0;
    double bent = 0.0;         // J, that went into material that bent for good
    std::vector<std::array<double, 2>> curve; // Time in ms and force in N
};

struct StudyResult {
    Study study; // As it was when it was solved
    meshing::VolumeMesh mesh;
    std::vector<ResultStep> steps;
    std::vector<Reaction> reactions;
    std::vector<MeshPart> parts;        // More than one only in a study of several parts, in the order of BodiesOf
    std::vector<ContactForce> contacts; // Of the parts that touch, in a stress study
    std::vector<BoltForce> bolts;       // In the order of the loads
    std::vector<WeldForce> welds;       // In a stress study, in the order of the parts
    std::vector<SpotTemperature> spots; // In the order of the loads
    std::vector<InfillLoad> infill;     // Of a printed part with infill, in a stress study
    kernel::Vec3 appliedForce;
    double massKg = 0.0;
    double seconds = 0.0;
    std::vector<std::string> warnings;
    /// Flow studies only. They have one step without values, and `mesh` is empty.
    std::optional<FlowResult> flow;
    /// Warping studies only. Their first step is the finished part, and the second one still has it on the bed.
    std::optional<WarpResult> warp;
    /// Impact studies only. Their first step has the highest stress of all moments, and the others are moments.
    std::optional<ImpactResult> impact;
    /// Cooling studies only. Their mesh has faces without elements, one for each part.
    std::optional<CoolingResult> cooling;
    /// Fatigue studies only. The stress is the one at the full load.
    std::optional<FatigueResult> fatigue;
};

/// What the results of this step can show, the most useful one first.
[[nodiscard]] std::vector<Quantity> QuantitiesOf(const StudyResult& result, std::size_t step);
/// One value for each node, or nothing when the step does not have the quantity.
[[nodiscard]] std::vector<double> ValuesOf(const StudyResult& result, std::size_t step, Quantity quantity);

struct Extreme {
    double value = 0.0;
    int node = -1;
};
struct Range {
    Extreme low;
    Extreme high;
};
[[nodiscard]] Range RangeOf(const std::vector<double>& values);

/// How hard the wind pushes the body along, for a flow around it.
struct Drag {
    double force = 0.0;       // N
    double coefficient = 0.0; // For the area that the wind sees
};
[[nodiscard]] std::optional<Drag> DragOf(const StudyResult& result);

/// How much to enlarge the displacements so that they can be seen.
[[nodiscard]] double SuggestedScale(const StudyResult& result, std::size_t step);

} // namespace spark3d::simulation
