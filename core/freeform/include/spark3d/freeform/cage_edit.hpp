#pragma once

#include "spark3d/freeform/cage.hpp"

#include <optional>
#include <vector>

namespace spark3d::freeform {

/// Parts of a cage: faces by index, and edges.
struct CageSelection {
    std::vector<int> faces;
    std::vector<CageEdge> edges;

    [[nodiscard]] bool IsEmpty() const { return faces.empty() && edges.empty(); }
};

enum class CageAction {
    Move,        // Moves, turns and scales the points of what is selected
    Extrude,     // Pulls faces out, with new faces around them
    InsertLoop,  // Cuts a row of faces in two, through the selected edge. See wholeRow
    Crease,      // Makes edges sharp
    Smooth,      // Makes sharp edges smooth again
    Delete,      // Takes faces away, which opens the form
    Refine,      // Four faces in the place of each selected one, or of all. The surface keeps its shape
    Bridge,      // New faces between two openings, or in the place of two groups of faces
    Fill,        // Closes the openings that the selected edges lie on
    Weld,        // Makes the edges of two openings the same edges
    Collapse,    // Makes all points of a selected edge or face one point
    Slide,       // Moves edges over the surface, towards the edges beside them
    Flatten,     // Puts the points of what is selected into one plane
    Straighten,  // Puts the points of a row of edges onto one line
    PullTo,      // Puts the surface at the selected points onto `target`
    Match,       // Lays a row of open edges onto the edges in `target`
    Freeze,      // Keeps the surface of the selected parts exactly as it is, in every later change
    Unfreeze,    // Lets the selected parts change again, or everything
    Symmetry,    // Keeps both sides of `mirror` alike from now on, or stops that without one
};

/// One change of a cage. Turns and scales are around the middle of the selected points.
struct CageEdit {
    CageAction action = CageAction::Move;
    CageSelection selection;
    kernel::Vec3 offset{};       // Move and Extrude
    double alongNormal = 0.0;    // The same, in the direction that the selection faces
    kernel::Vec3 turnDegrees{};  // Around X, then Y, then Z
    double scale = 1.0;
    /// InsertLoop: where to cut the edge, from 0 to 1. Slide: how far to go to the edges beside, from -1
    /// to 1.
    double position = 0.5;
    bool wholeRow = true;        // InsertLoop: goes on through all faces, or only joins the selected edges
    int segments = 3;            // Bridge: how many rows of faces, from 1 to 20
    double arch = 1.0;           // Bridge: how far it goes straight out before it bends over
    /// Bridge and Weld: a selected edge stands for all edges around its opening. Match: for the whole side
    /// of a sheet, up to its corners.
    bool wholeOpenings = true;
    kernel::Shape target{};      // PullTo: a face or body. Match: an edge or a wire
    kernel::Shape targetFace{};  // Match: also runs on smoothly from this face, which `target` borders
    bool keepOtherSide = false;  // Symmetry: the side that the plane faces away from is the one to copy
    /// Does the same on the other side of this plane, where the cage has matching parts.
    std::optional<kernel::Plane3> mirror{};
};

/// The cage after a change. Fails, with the reason, when the change makes no sense.
[[nodiscard]] kernel::Result<Cage> Edit(const Cage& cage, const CageEdit& edit);

/// The middle of the points of a selection, and the direction that it faces, of length 1. The
/// direction is 0 when the selection faces all ways.
struct SelectionFrame {
    kernel::Vec3 middle{};
    kernel::Vec3 normal{};
};
[[nodiscard]] SelectionFrame FrameOf(const Cage& cage, const CageSelection& selection);

/// The largest distance of the edges from `target`, after Match.
[[nodiscard]] double LargestGap(const Cage& cage, const std::vector<CageEdge>& edges, const kernel::Shape& target);

/// For `targetFace`: the face at an edge of a body that runs on towards a place, or the other one. Null when
/// there is none.
[[nodiscard]] kernel::Shape FaceBeside(const kernel::Shape& body, int edge, const kernel::Vec3& towards, bool other);

} // namespace spark3d::freeform
