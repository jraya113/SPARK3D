#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <vector>

namespace spark3d::kernel {

// Solids from computed outlines, such as the teeth of a gear. An outline is one closed loop of
// lines, arcs and splines around the origin, each starting where the one before it ends. That is
// much faster than MakeProfileFaces, which looks for loops among curves in any order.

/// Moves the outline up by `height` while it turns by `turnDegrees` around the Z axis. With a turn
/// of 0 the sides are straight. The solid starts at Z = 0.
[[nodiscard]] Result<Shape> ExtrudeOutline(const std::vector<ProfileCurve>& outline, double height,
                                           double turnDegrees = 0.0);

/// A solid with sides that run straight towards the origin, such as a bevel gear. Seen from the
/// origin, the outline has the size that it is given at `outlineHeight`. It goes once around the axis
/// and is made of arcs around the origin and of splines. The large end is the cone around the Z axis
/// through `outer` and `inner`, of which u is the distance from the axis and v the height, and it is
/// flat inside `inner`. The small end is the large one, `share` times as far from the origin.
[[nodiscard]] Result<Shape> ExtrudeTowardsOrigin(const std::vector<ProfileCurve>& outline, double outlineHeight,
                                                 const Vec2& outer, const Vec2& inner, double share);

/// A round wire along a smooth curve through the points.
[[nodiscard]] Result<Shape> MakeRoundWire(const std::vector<Vec3>& points, double diameter);

/// A solid that goes once around and closes, such as a groove for a cam. Each loop has the way of one corner
/// of its section, as points of which the last one is not the first one again. All have as many points.
[[nodiscard]] Result<Shape> MakeClosedBand(const std::vector<std::vector<Vec3>>& loops);

/// Turns a closed outline in the X-Z half plane around the Z axis. `u` is the distance from the
/// axis and `v` the height.
[[nodiscard]] Result<Shape> TurnOutline(const std::vector<ProfileCurve>& outline);

/// The same for a polygon.
[[nodiscard]] Result<Shape> TurnPolygon(const std::vector<Vec2>& corners);

} // namespace spark3d::kernel
