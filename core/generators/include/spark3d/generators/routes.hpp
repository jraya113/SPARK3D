#pragma once

#include "spark3d/generators/connectors.hpp"
#include "spark3d/generators/frames.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace spark3d::generators {

// Pipes, bent tubes and cables along lines. Lines that meet at their ends form a route. At a corner
// the route bends, and where three or more lines meet it branches.

/// A flat flange for welding, EN 1092-1 type 01 for 16 bar.
struct FlangeSize {
    double outer = 0.0;
    double boltCircle = 0.0;
    int bolts = 0;
    double hole = 0.0;
    double thickness = 0.0;
};

struct PipeSize {
    std::string name;    // "DN 50"
    double outer = 0.0;  // Outside diameter in mm
    double wall = 0.0;
    double elbow = 0.0;  // Radius of the middle of a long elbow
    FlangeSize flange{}; // No bolts when there is none
};

/// Saved documents hold the number of the list and the place in it, so append and never reorder.
enum class PipeStandard {
    En10220,    // DN 15 to 200, normal wall
    AsmeSch40,  // NPS 1/2 to 8, schedule 40
};
[[nodiscard]] const std::vector<PipeSize>& PipeSizes(PipeStandard standard);

struct PipeSpec {
    double outer = 20.0;
    double wall = 2.0;
    double bendRadius = 40.0; // Of the middle of the pipe
    bool pieces = false;      // Straight pipes and elbows apart, to weld. Otherwise one bent tube
    FlangeSize flange{};      // At the open ends, when it has bolts
};

/// A place where a route starts, such as an opening of a part, and the way out of the part there.
struct RoutePort {
    kernel::Vec3 at{};
    kernel::Vec3 out{0.0, 0.0, 1.0};
};

/// Saved documents hold the numbers.
enum class RouteStyle {
    AlongAxes, // Only along x, y and z. Goes straight across where that leaves no room for the bends
    Direct,
};
struct PortRouteSpec {
    RouteStyle style = RouteStyle::AlongAxes;
    double straight = 0.0; // Length straight out of each place, before the first bend. 0 finds one
    double least = 0.0;    // What stays straight at each place when `straight` is 0
    double bendRadius = 40.0;
};

/// Lines that connect two places, or that connect places to the open ends of the `middle` lines.
/// They come first, in the order of the places. They do not keep clear of parts in between.
[[nodiscard]] kernel::Result<std::vector<FrameLine>> ConnectPorts(
    const std::vector<RoutePort>& ports, const std::vector<FrameLine>& middle, const PortRouteSpec& spec);

/// An open end of a route.
struct RouteEnd {
    kernel::Vec3 at{};
    kernel::Vec3 out{};
    double straight = 0.0; // Length of the line that ends there, 0 for an arc
};
[[nodiscard]] std::vector<RouteEnd> RouteEnds(const std::vector<FrameLine>& lines);

struct PipePart {
    enum class Kind { Tube, Pipe, Elbow, Flange };
    Kind kind = Kind::Tube;
    kernel::Shape shape;
    double length = 0.0; // Along the middle, before a branch is fitted
    double angle = 0.0;  // Elbows only, in degrees
};

/// One bend of a tube, the way a bending machine takes it.
struct TubeBend {
    double feed = 0.0;     // Straight length before the bend
    double rotation = 0.0; // Turn of the tube since the bend before, in degrees
    double angle = 0.0;
};
struct TubeFacts {
    double length = 0.0; // Straight length to cut
    double last = 0.0;   // Straight length after the last bend
    std::vector<TubeBend> bends;
};

struct PipeRoute {
    std::vector<PipePart> parts;
    std::vector<TubeFacts> tubes; // One for each run. A branch starts a run of its own
};
[[nodiscard]] kernel::Result<PipeRoute> MakePipe(const std::vector<FrameLine>& lines, const PipeSpec& spec);

/// The lengths and bends alone, without any solids.
[[nodiscard]] kernel::Result<std::vector<TubeFacts>> DescribePipe(
    const std::vector<FrameLine>& lines, double bendRadius);

// --- Cable harness ---

struct WireSize {
    double area = 0.0;     // Of the copper, mm^2
    double diameter = 0.0; // With its insulation
};
/// Thin-walled wires for vehicles, ISO 6722.
[[nodiscard]] const std::vector<WireSize>& WireSizes();
[[nodiscard]] double WireDiameter(double area);

struct HarnessWire {
    int from = 0; // Open ends of the route, by their place in HarnessEnds
    int to = 1;
    double area = 0.5;
};

struct HarnessSpec {
    std::vector<HarnessWire> wires;
    double sleeve = 0.5;     // Thickness of the tape or sleeve around the wires
    double bendFactor = 4.0; // Radius of a bend, as a multiple of the diameter
    double slack = 0.0;      // Extra length of each wire, in mm
    std::vector<ConnectorKind> connectors; // By end, as in HarnessEnds. Ends that are missing have none
    double pitch = 2.54;                   // Of the contacts in the connectors
    std::vector<int> contacts; // By end. 0, or none given, for as many as wires end there
};

struct HarnessConnector {
    int end = 0;
    ConnectorSpec spec;
    kernel::Shape shape;
};

/// The part of a cable between two ends or branches. The same nodes meet at the same place.
struct HarnessRun {
    std::size_t first = 0;
    std::size_t last = 0;
    int firstEnd = -1; // As in HarnessEnds, or -1 for a branch
    int lastEnd = -1;
    double length = 0.0; // Along the bends
    double diameter = 0.0;
    std::vector<int> wires; // Their places in HarnessSpec::wires
};

struct Harness {
    kernel::Shape shape;
    std::vector<HarnessRun> runs; // Without those that no wire takes
    std::vector<double> wireLengths; // Slack included
    double thickest = 0.0;           // Largest diameter of the bundle
    std::vector<HarnessConnector> connectors; // At ends without a wire there is none.
};

/// The open ends of the route, in the order of its lines.
[[nodiscard]] std::vector<kernel::Vec3> HarnessEnds(const std::vector<FrameLine>& lines);
[[nodiscard]] kernel::Result<Harness> MakeHarness(const std::vector<FrameLine>& lines, const HarnessSpec& spec);
/// The same without any shapes, which takes no time.
[[nodiscard]] kernel::Result<Harness> DescribeHarness(const std::vector<FrameLine>& lines, const HarnessSpec& spec);

/// The diameter of a bundle of round wires.
[[nodiscard]] double BundleDiameter(const std::vector<double>& wireDiameters);

} // namespace spark3d::generators
