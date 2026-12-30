#pragma once

#include "part_shapes.hpp"

#include <vector>

// Bearings around the Z axis from Z = 0 up. The outer sizes are exact. What lies inside is only a
// likeness, with a little room between the solids, so that no two of them touch.
namespace spark3d::generators::bearings {

using parts::Made;

/// A ring with small chamfers on its corners.
[[nodiscard]] Made Ring(double inner, double outer, double from, double to, double chamfer);
/// `parts` and copies of `element` on a circle around the axis.
[[nodiscard]] Made Assemble(const std::vector<Made>& parts, const Made& element, double elementSize, double circle);

/// In mm. The width is that of the whole bearing.
struct Size {
    double bore = 0.0;
    double outer = 0.0;
    double width = 0.0;
};

struct BallOptions {
    bool shields = false;
    bool angular = false; // One shoulder of the outer ring is low
    double flange = 0.0;  // Diameter, or 0 without one
    double flangeWidth = 0.0;
};
[[nodiscard]] Made DeepGroove(const Size& size, const BallOptions& options = {});
[[nodiscard]] Made SelfAligning(const Size& size);
[[nodiscard]] Made DoubleRow(const Size& size); // Two rows of balls in grooves
/// The inner ring has no shoulders and slides out.
[[nodiscard]] Made PlainInnerRollers(const Size& size);
[[nodiscard]] Made SphericalRollers(const Size& size);
/// `inner` and `cup` are the widths of the two rings.
[[nodiscard]] Made TaperedRollers(const Size& size, double inner, double cup);
[[nodiscard]] Made ThrustBalls(const Size& size);
/// Needles in one flat cage.
[[nodiscard]] Made ThrustNeedles(const Size& size);
/// Needles in a thin drawn shell, which has a floor with `closed`.
[[nodiscard]] Made DrawnNeedles(const Size& size, bool closed);
/// Needles in a solid ring without an inner one.
[[nodiscard]] Made RingNeedles(const Size& size);

/// A bearing that goes into a housing with a round seat. The width is that of the inner ring.
struct Insert {
    Size size;
    double ring = 0.0;   // Width of the outer ring
    double offset = 0.0; // From the lower end of the inner ring to the middle of the outer one
};
/// The middle of the outer ring lies at Z = `middle`.
[[nodiscard]] Made InsertBearing(const Insert& insert, double middle);

/// Its foot stands on Z = 0 and the shaft runs along Y.
struct PillowBlock {
    double height = 0.0; // Of the shaft
    double length = 0.0;
    double bolts = 0.0; // Between them
    double width = 0.0;
    double hole = 0.0;
    double foot = 0.0; // Thickness
    double top = 0.0;  // The whole height
};
[[nodiscard]] Made PillowBlockUnit(const Insert& insert, const PillowBlock& block);

/// Stands on Z = 0 with the shaft along Z.
struct Flange {
    double length = 0.0;
    double width = 0.0; // Across, for two bolts. 0 for a square one with four
    double bolts = 0.0; // Between them
    double hole = 0.0;
    double plate = 0.0;  // Thickness
    double hub = 0.0;    // Height
    double middle = 0.0; // Of the bearing, above the foot
};
[[nodiscard]] Made FlangeUnit(const Insert& insert, const Flange& flange);

} // namespace spark3d::generators::bearings
