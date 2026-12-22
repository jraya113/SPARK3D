#pragma once

#include "spark3d/kernel/sketch_profile.hpp"

#include <optional>
#include <vector>

namespace spark3d::sketch {

using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

[[nodiscard]] double Distance(const Vec2& a, const Vec2& b);

/// Distance from `at` to the nearest place on the curve.
[[nodiscard]] double DistanceTo(const ProfileCurve& curve, const Vec2& at);

/// How far along a line or arc a point lies: 0 at its start and 1 at its end, and beyond that
/// outside. Along a circle it runs from 0 to 1 once around.
[[nodiscard]] double ParameterAt(const ProfileCurve& curve, const Vec2& at);
[[nodiscard]] Vec2 PointAt(const ProfileCurve& curve, double parameter);

/// The part of an endless line, or of the full circle, that starts at the given end of the curve
/// and runs away from it.
[[nodiscard]] ProfileCurve BeyondEnd(const ProfileCurve& curve, bool atEnd);

/// The chain moved sideways by `distance`, to the left of its direction. The curves must follow
/// each other from end to start, except that `reversed[i]` ones run backwards. Empty when a curve
/// would vanish.
[[nodiscard]] std::optional<std::vector<ProfileCurve>> OffsetChain(
    const std::vector<ProfileCurve>& chain, const std::vector<bool>& reversed, bool closed,
    double distance);

/// Area within a closed chain, positive when it runs counter-clockwise.
[[nodiscard]] double SignedArea(const std::vector<ProfileCurve>& chain, const std::vector<bool>& reversed);

} // namespace spark3d::sketch
