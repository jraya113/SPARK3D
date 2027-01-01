#pragma once

#include "link_motion.hpp"
#include "solver_math.hpp"

#include <array>
#include <string>
#include <utility>
#include <vector>

// What each kind of constraint asks of its parts.
namespace spark3d::assembly::solving {

/// How `second` should point: 1 along `first`, -1 against it, 0 where that does not matter.
[[nodiscard]] double WantedSense(const PartConstraint& c, double current);

[[nodiscard]] double TurnBetween(const Datum& a, const Datum& b);

/// Why the solver cannot use a constraint, or nothing.
[[nodiscard]] std::string Problem(const PartConstraint& c);

/// Why a link cannot be used, or nothing.
[[nodiscard]] std::string LinkProblem(const PartConstraint& c, const std::vector<PartConstraint>& all);

/// The parts that a constraint moves, also through the joints that it links. -1 stands for none.
[[nodiscard]] std::array<int, 4> PartsOf(const PartConstraint& c, const std::vector<PartConstraint>& all);

[[nodiscard]] double TurnOf(const PartConstraint& joint, const std::vector<RigidPart>& parts);

[[nodiscard]] double SlideOf(const PartConstraint& joint, const std::vector<RigidPart>& parts);

/// The factors in: factorA * (first value) + factorB * (second value) = phase, in radians.
[[nodiscard]] std::pair<double, double> FactorsOf(const PartConstraint& c, const Link& link);

/// How far a link is from being met.
[[nodiscard]] double LinkResidual(const PartConstraint& c, const Link& link, const std::vector<PartConstraint>& all,
                    const std::vector<RigidPart>& parts, double size);

/// How far a constraint is from being met, as a list of numbers that all have to be 0. The list has
/// the same length at every place.
void AddResiduals(const PartConstraint& c, double sense, const Plane3& placeA, const Plane3& placeB, const Plane3& placeC,
                  double size, bool withLimits, std::vector<double>& out);

/// The direction that `second` has to follow, in the model.
[[nodiscard]] Vec3 Along(const PartConstraint& c, const std::vector<RigidPart>& parts);

} // namespace spark3d::assembly::solving
