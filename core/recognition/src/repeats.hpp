#pragma once

#include "steps.hpp"

#include <functional>
#include <optional>
#include <vector>

namespace spark3d::recognition {

/// Joins neighboring steps that make the same shape several times. Measured
/// shapes differ by up to `slack`.
[[nodiscard]] std::vector<Step> JoinEqual(const std::vector<Step> &steps,
                                          double slack);

/// How the first of these flat faces has to be repeated to make all of them.
/// None when they do not follow a rule. The faces are sorted so that the
/// original comes first. `isAxis` tells whether something round goes around an
/// axis.
[[nodiscard]] std::optional<Repeat>
RepeatOfFaces(std::vector<TopoDS_Shape> &faces, const gp_Dir &normal,
              double slack, const std::function<bool(const gp_Ax1 &)> &isAxis);
/// The same for the centers of holes. Two holes stay as they are.
[[nodiscard]] std::optional<Repeat>
RepeatOfPoints(std::vector<gp_Pnt> &points, const gp_Dir &normal, double slack,
               const std::function<bool(const gp_Ax1 &)> &isAxis);

} // namespace spark3d::recognition
