#pragma once

#include "spark3d/scan/regions.hpp"

#include <optional>
#include <vector>

namespace spark3d::scan {

/// What the designer of the part probably meant, although the scan does not say it exactly.
struct ExactOptions {
    double reach = 0.0;     // How far a surface may move for it, in mm. 0 takes it from the scan, see ScanMesh::UsualReach
    bool directions = true; // Parallel, square, along the axes of the model, or at an angle of whole 5 degrees
    bool axes = true;       // Round shapes that nearly share an axis get the same one. Only with `directions`
    bool sizes = true;      // Diameters, radii and angles become round numbers
    bool places = false;    // So do the distances from the origin. That needs a scan that has been placed
    std::vector<double> steps{10.0, 5.0, 1.0, 0.5, 0.1}; // Round numbers in mm, the coarsest first
};

/// Sizes that the user typed for a region. They count more than the scan.
struct GivenSize {
    int region = 0;
    std::optional<double> radius{};
    std::optional<double> tubeRadius{};
    std::optional<double> halfAngle{};
};

/// The part of an exact shape that a region covers. Lengths are in mm and angles in degrees.
struct ExactSurface {
    int region = 0;
    FittedShape measured; // As the scan has it
    FittedShape shape;    // As the designer probably meant it
    double moved = 0.0;   // The most that `shape` is away from `measured`, at the points of the region
    bool isTurned = false;   // Got a common direction,
    bool isCentered = false; // a common axis,
    bool isRounded = false;  // or a round size
    bool hollow = false;

    /// A plane reaches from `u0` to `u1` along `xAxis` and from `v0` to `v1` across it, from its origin on.
    /// The others go around their axis from `u0` to `u1`, counted from `xAxis` on. `v` counts along the axis of
    /// a cylinder or a cone, up from the middle of a ball, and around the tube of a ring from the outside on.
    Vec3 xAxis{1.0, 0.0, 0.0};
    double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
};

} // namespace spark3d::scan
