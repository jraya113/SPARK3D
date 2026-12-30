#pragma once

#include "spark3d/kernel/sketch_profile.hpp"

#include <vector>

namespace spark3d::kernel {

/// A straight or round stretch of an outline
struct PathPiece {
    Vec2 from{};
    Vec2 to{};
    Vec2 center{};     // Of an arc
    double turn = 0.0; // Of an arc, in radians, counter-clockwise. 0 is straight. A whole circle has one piece

    [[nodiscard]] double Length() const noexcept;
    /// The place after this part of the way, from 0 to 1
    [[nodiscard]] Vec2 At(double part) const noexcept;
};

/// A closed line. Each piece begins where the one before it ends.
using PathLoop = std::vector<PathPiece>;

/// What to cut out of a sheet
struct FlatOutline {
    PathLoop border;             // Counter-clockwise
    std::vector<PathLoop> holes; // Clockwise
    double thickness = 0.0;      // 0 for an outline that was drawn
    double area = 0.0;           // Without the holes
    bool isExact = true;         // False when the body has more than upright edges, such as a chamfer or a pocket
};

/// Finds the two largest flat sides of a body that lie opposite each other, and gives the outline of the larger one,
/// as seen from outside. Other curves than lines and arcs become arcs that are at most `tolerance` away.
[[nodiscard]] Result<FlatOutline> FindFlatOutline(const Shape& body, double tolerance = 0.01);

/// The outline that curves enclose, such as those of a sketch or a flat pattern
[[nodiscard]] Result<FlatOutline> OutlineOf(const std::vector<ProfileCurve>& curves, double tolerance = 0.01);

/// The lines at this distance outside of a closed line, or inside for a negative one. Corners outside become round.
/// There can be several, or none when nothing is left inside. They run like `loop`.
[[nodiscard]] Result<std::vector<PathLoop>> OffsetLoop(const PathLoop& loop, double distance);

} // namespace spark3d::kernel
