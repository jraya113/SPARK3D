#pragma once

#include "spark3d/kernel/kernel_types.hpp"

namespace spark3d::kernel {

/// How a solid is bent around a line, as if it had been made flat and then folded.
struct BendSpec {
    Vec3 point;                 // On the bend line
    Vec3 line;                  // Direction of the bend line, which lies in the neutral plane
    Vec3 up;                    // Normal of the neutral plane. Lengths in that plane stay the same
    double radius = 10;         // From the axis of the bend to the neutral plane
    double angleDegrees = 90;   // Positive bends towards `up`, negative away from it. Up to 360
    bool otherSide = false;     // Bends what lies on the side of cross(up, line) instead of cross(line, up)
    bool centered = false;      // The line is the middle of the bent zone instead of its start
};

/// Bends the solid. It begins to bend at the line, follows an arc that is `radius` times the angle long
/// in the neutral plane, and goes on straight behind it. What lies before the bent zone stays where it
/// is. The body may end within the zone.
///
/// Fails when nothing lies in the bent zone, when the body there reaches the axis of the bend, and when
/// the bent body would cut into itself.
[[nodiscard]] Result<Shape> BendSolid(const Shape& solid, const BendSpec& spec, TopologyHistory* history = nullptr);

} // namespace spark3d::kernel
