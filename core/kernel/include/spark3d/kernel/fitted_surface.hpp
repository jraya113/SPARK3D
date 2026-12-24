#pragma once

#include "spark3d/kernel/kernel_types.hpp"

namespace spark3d::kernel {

/// A piece of an exact surface, such as one that was fitted to a region of a scan.
struct FittedSurface {
    enum class Kind { Plane, Cylinder, Cone, Ball, Ring };
    Kind kind = Kind::Plane;
    /// The middle of a plane, a ball or a ring, a place on the axis of a cylinder, or the tip of a cone. The normal
    /// is the axis. A cone opens along it.
    Plane3 place;
    double radius = 0.0;     // Of a ring: from its middle to the middle of the tube
    double tubeRadius = 0.0; // Only of a ring
    double angleDegrees = 0.0; // Only of a cone, from one side to the other
    /// A plane goes from `fromU` to `toU` along the X direction, and from `fromV` to `toV` along Y, in mm. For the
    /// others, U is the angle around the axis in degrees. V is the distance along the axis, or the angle up from
    /// the middle of a ball, or around the tube of a ring from the outside on.
    double fromU = 0.0, toU = 0.0, fromV = 0.0, toV = 0.0;
    double extend = 0.0;  // Makes the piece larger on every side, in mm
    bool inward = false;  // The front of a round one looks to its axis, as in a hole
};

[[nodiscard]] Result<Shape> MakeFittedSurface(const FittedSurface& surface);

} // namespace spark3d::kernel
