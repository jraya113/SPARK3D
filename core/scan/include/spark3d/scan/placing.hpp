#pragma once

#include "spark3d/scan/regions.hpp"

#include <optional>
#include <vector>

namespace spark3d::scan {

enum class Side { Bottom, Top, Front, Back, Left, Right };

/// What of a scan goes where. A scanner knows nothing about the axes of the model.
struct Placing {
    FittedShape flat;                  // A plane that lies on an origin plane afterwards, facing the way of `side`
    Side side = Side::Bottom;
    std::optional<FittedShape> square; // A plane or axis that lines up with the nearest axis
    int quarterTurns = 0;              // After that, counter-clockwise around the axis across the flat side
    std::optional<FittedShape> center; // Something round whose axis goes through the origin
};

/// A turn around an axis through the origin, and a shift after it.
struct Motion {
    Vec3 axis{0.0, 0.0, 1.0};
    double angleDeg = 0.0;
    Vec3 shift{};

    [[nodiscard]] Vec3 Moved(const Vec3& point) const;
};

/// The move that brings the scan to its place. Without `placing.center`, the middle of `points` comes to the origin.
[[nodiscard]] Result<Motion> MotionTo(const Placing& placing, const std::vector<Vec3>& points);

} // namespace spark3d::scan
