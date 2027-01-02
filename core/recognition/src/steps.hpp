#pragma once

#include "geometry.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <optional>
#include <variant>
#include <vector>

namespace spark3d::recognition {

/// Rounded or bevelled edges.
struct BlendStep {
    bool chamfer = false;
    double size = 0.0;       // Radius, or the length cut off the first face
    double secondSize = 0.0; // On the other face of a chamfer. 0 means the same
    bool flipped = false;
    std::vector<TopoDS_Edge> edges; // The sharp ones, as they were before
    double apart = 0.0;             // How much the volume may differ because of free forms, in mm3
};

/// Copies of a shape in equal steps.
struct Repeat {
    enum class Kind { Circle,
                      Grid,
                      Mirror };
    Kind kind = Kind::Grid;
    int countX = 1, countY = 1; // With the original. A circle and a mirror only have the first
    double stepX = 0.0, stepY = 0.0;
    gp_Dir alongX{1.0, 0.0, 0.0}, alongY{0.0, 1.0, 0.0};
    gp_Ax1 axis{}; // Of the circle, or the normal of the mirror at a point on it
};

/// Equal holes that start in one plane.
struct HoleStep {
    kernel::HoleSpec spec;       // Without the axis
    std::vector<gp_Pnt> places;
    gp_Dir into;
};

/// A profile that was given depth.
struct PrismStep {
    TopoDS_Shape profile; // Flat faces, at the place where the sketch goes
    gp_Dir direction;
    double length = 0.0;
    kernel::BooleanOp op = kernel::BooleanOp::Fuse;
    bool through = false; // A cut that leaves the body at both ends
    double taper = 0.0;   // How much the sides lean inwards along the direction, in degrees
    TopoDS_Shape end{};   // The profile at the other end. Only with a taper
};

/// A profile that was turned all the way around an axis.
struct TurnStep {
    TopoDS_Shape profile;
    gp_Ax1 axis;
    gp_Dir normal; // Of the plane of the profile
    kernel::BooleanOp op = kernel::BooleanOp::Fuse;
};

/// Hollowed out from one open face, with the same wall everywhere.
struct ShellStep {
    gp_Pnt at; // On the face that is open
    gp_Dir normal;
    double wall = 0.0;
    double apart = 0.0; // How much the volume may differ because of free forms, in mm3
};

/// A round profile that was moved along a path in one plane.
struct SweepStep {
    std::vector<TopoDS_Edge> path; // Lines and arcs, in order
    gp_Pnt start;
    gp_Dir along;  // Of the path at its start
    gp_Dir across; // Normal of the plane of the path
    double radius = 0.0;
    kernel::BooleanOp op = kernel::BooleanOp::Fuse;
};

/// A body between two outlines in parallel planes.
struct LoftStep {
    TopoDS_Shape bottom, top; // Flat faces
    gp_Dir direction;         // From the bottom to the top
    double length = 0.0;
    double startWeight = 0.0, endWeight = 0.0; // As in kernel::LoftSpec
};

/// A flat profile that was wound around an axis, such as a thread.
struct CoilStep {
    TopoDS_Shape profile; // In a plane with the axis
    gp_Ax1 axis;
    double pitch = 0.0;
    double turns = 0.0;
    bool leftHanded = false;
    kernel::BooleanOp op = kernel::BooleanOp::Cut;
    double apart = 0.0; // How much the volume may differ, because helical faces are only close, in mm3
};

/// A screw thread that the Thread feature cuts into a round face.
struct ThreadStep {
    gp_Ax1 start; // At the end of the face where the thread begins, and the way it goes from there
    double radius = 0.0; // Of the face
    double pitch = 0.0;
    double length = 0.0;
    bool leftHanded = false;
    double apart = 0.0; // As in CoilStep
};

struct Step {
    std::variant<BlendStep, HoleStep, PrismStep, TurnStep, ShellStep, SweepStep, LoftStep, CoilStep, ThreadStep> what;
    double volume = 0.0;    // Of the part after this step
    TopoDS_Shape result{};  // The part after this step. Null for the steps of the base shape
};

/// A step that was taken off a part, and what is left without it.
struct Peeled {
    Step step;
    TopoDS_Shape rest;
};

class Deadline {
public:
    explicit Deadline(double seconds, const std::atomic<bool>* cancelled = nullptr)
        : cancelled_(cancelled),
          end_(std::chrono::steady_clock::now() +
               std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(seconds))) {}
    /// One that ends after a part of the time that is left.
    [[nodiscard]] Deadline Share(double part) const {
        const std::chrono::duration<double> left = end_ - std::chrono::steady_clock::now();
        return Deadline(part * std::max(left.count(), 0.0), cancelled_);
    }
    [[nodiscard]] bool Cancelled() const { return cancelled_ != nullptr && *cancelled_; }
    [[nodiscard]] bool Passed() const { return Cancelled() || std::chrono::steady_clock::now() > end_; }

private:
    const std::atomic<bool>* cancelled_;
    std::chrono::steady_clock::time_point end_;
};

// Each of these looks for one kind of feature that was made last, takes it off and checks that
// putting it back gives the same part. They return the steps in the order in which they came off,
// or nothing. `slack` is how far measured surfaces may be off, in mm, or 0.
[[nodiscard]] std::vector<Peeled> PeelBlends(const TopoDS_Shape& part, const Deadline& deadline, double slack);
/// The ones beside freely formed faces, which take much longer.
[[nodiscard]] std::vector<Peeled> PeelBlendsAtFreeForms(const TopoDS_Shape& part, const Deadline& deadline, double slack);
/// Those along grooves in a turned body, and the grooves with them.
[[nodiscard]] std::vector<Peeled> PeelGrooveBlends(const TopoDS_Shape& part, const Deadline& deadline, double slack);
[[nodiscard]] std::vector<Peeled> PeelHoles(const TopoDS_Shape& part, const Deadline& deadline, double slack);
/// Threads and other grooves and ridges around a cylinder.
[[nodiscard]] std::vector<Peeled> PeelCoils(const TopoDS_Shape& part, const Deadline& deadline, double slack);
/// A Shell with one open face.
[[nodiscard]] std::vector<Peeled> PeelShells(const TopoDS_Shape& part, const Deadline& deadline, double slack);
/// A Shell with ribs, posts or a lip that were added afterwards.
[[nodiscard]] std::vector<Peeled> PeelFurnishedShells(const TopoDS_Shape& part, const Deadline& deadline, double slack);
/// The bore of a bent pipe.
[[nodiscard]] std::vector<Peeled> PeelBores(const TopoDS_Shape& part, const Deadline& deadline, double slack);
[[nodiscard]] std::vector<Peeled> PeelPockets(const TopoDS_Shape& part, const Deadline& deadline, double slack);

/// Steps that build the whole part from nothing. Empty when there is no sensible way.
[[nodiscard]] std::vector<Step> ExplainBase(const TopoDS_Shape& part, const Deadline& deadline);

// Parts of it, for bodies that are neither extruded nor turned
struct FaceGraph;
/// The whole part as one extrusion with slanted sides, all at the same angle.
[[nodiscard]] std::optional<PrismStep> AsTapered(const FaceGraph& graph);
/// Bent bars and the outsides of bent pipes that the part contains.
[[nodiscard]] std::vector<SweepStep> SweepsIn(const FaceGraph& graph);
/// Extrusions and lofts on top of each other, with at least one loft or slanted side.
[[nodiscard]] std::vector<Step> ExplainLayers(const FaceGraph& graph, const Deadline& deadline);

enum class WallEnd { Near,
                     Far };
/// At which end of this round face the thread begins. Empty when it is another face.
[[nodiscard]] std::optional<WallEnd> EndOfWall(const kernel::Result<kernel::CylinderFace>& wall, const ThreadStep& step);

/// What the step adds or cuts off, made just as its feature makes it. Null when that fails.
[[nodiscard]] TopoDS_Shape SolidOf(const PrismStep& step);
[[nodiscard]] TopoDS_Shape SolidOf(const SweepStep& step);
[[nodiscard]] TopoDS_Shape SolidOf(const LoftStep& step);
[[nodiscard]] TopoDS_Shape SolidOf(const CoilStep& step);

} // namespace spark3d::recognition
