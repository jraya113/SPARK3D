#pragma once

#include "spark3d/aircraft/airfoil.hpp"

#include <vector>

namespace spark3d::aircraft {

/// One cross section of a wing. X runs backwards along the airplane, Y to the right and Z up.
struct WingStation {
    double spanMm = 0.0; // From the root, measured along the wing
    double chordMm = 200.0;
    double leadingEdgeMm = 0.0; // How far the leading edge lies behind that of the root
    double twistDeg = 0.0;      // Nose up is positive. Turns around the quarter point of the chord
    double dihedralDeg = 0.0;   // Of the piece from here outwards
    Airfoil airfoil;
};

struct WingSpec {
    std::vector<WingStation> stations; // From the root to the tip
    kernel::Vec3 rootLeadingEdge{};
    double incidenceDeg = 0.0;   // Nose up is positive. Added to the twist of every station
    double trailingEdgeMm = 0.8; // Thickness of the trailing edge, so that it can be made
    bool mirrored = true;        // Both sides, joined at the root
    bool fin = false;            // Stands upright instead, on one side only
};

struct WingFigures {
    double areaMm2 = 0.0; // Seen from above, or from the side for a fin
    double spanMm = 0.0;
    double aspectRatio = 0.0;
    double meanChordMm = 0.0;    // Mean aerodynamic chord
    kernel::Vec3 quarterChord{}; // Where the lift acts, on the center plane if mirrored
};

[[nodiscard]] kernel::Result<WingFigures> MeasureWing(const WingSpec& wing);

/// A solid with straight pieces between the stations.
[[nodiscard]] kernel::Result<kernel::Shape> MakeWing(const WingSpec& wing);

/// Where the center of gravity must stay ahead of for the airplane to be stable.
struct Balance {
    double neutralPointMm = 0.0; // X position
    /// How far the center of gravity lies ahead of it, as a part of the mean chord. Negative is
    /// unstable. Common values are 0.05 to 0.2.
    double staticMargin = 0.0;
};

/// A quick estimate for a wing with a tail behind it, at low speed and small angles. It leaves out
/// the fuselage and the propeller, which usually move the neutral point forward.
[[nodiscard]] kernel::Result<Balance> EstimateBalance(const WingSpec& wing, const WingSpec& tail,
                                                      double centerOfGravityMm);

} // namespace spark3d::aircraft
