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
    InsertLoop,  // Cuts a row of faces in two, through the selected edge
    Crease,      // Makes edges sharp
    Smooth,      // Makes sharp edges smooth again
    Delete,      // Takes faces away, which opens the form
    Refine,      // Four faces in the place of each one. The surface stays the same
    Bridge,      // New faces between two openings, or in the place of two groups of faces
    Fill,        // Closes the openings that the selected edges lie on
    Weld,        // Makes the edges of two openings the same edges
    Collapse,    // Makes all points of a selected edge or face one point
};

/// One change of a cage. Turns and scales are around the middle of the selected points.
struct CageEdit {
    CageAction action = CageAction::Move;
    CageSelection selection;
    kernel::Vec3 offset{};       // Move and Extrude
    double alongNormal = 0.0;    // The same, in the direction that the selection faces
    kernel::Vec3 turnDegrees{};  // Around X, then Y, then Z
    double scale = 1.0;
    double position = 0.5;       // InsertLoop: where to cut the edge, from 0 to 1
    int segments = 3;            // Bridge: how many rows of faces, from 1 to 20
    double arch = 1.0;           // Bridge: how far it goes straight out before it bends over
    /// Bridge and Weld: a selected edge stands for all edges around its opening.
    bool wholeOpenings = true;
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

} // namespace spark3d::freeform
