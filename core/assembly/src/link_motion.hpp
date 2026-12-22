#pragma once

#include "spark3d/assembly/constraint_types.hpp"

#include <optional>
#include <vector>

namespace spark3d::assembly {

/// The motion that a link reads from one of its joints. `sign` is -1 when the joint names the moving
/// part first, so that a turn is always that of the moving part around the axis.
struct LinkedJoint {
    int joint = -1;
    double sign = 1.0;
};

/// What stays the same for a link while the parts move.
struct Link {
    LinkedJoint first;
    LinkedJoint second;
    double axes = 1.0; // -1 when the axes of two gears point against each other
    /// When a held joint sets the motion: the value that one of the joints takes on. It counts full
    /// turns, which cannot be seen from the places of the parts.
    std::optional<double> firstValue;
    std::optional<double> secondValue;
};

} // namespace spark3d::assembly
