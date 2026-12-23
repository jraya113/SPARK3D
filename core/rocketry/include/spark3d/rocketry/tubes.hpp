#pragma once

#include "spark3d/rocketry/rocket_design.hpp"
#include "spark3d/rocketry/staging.hpp"
#include "spark3d/rocketry/vertical_flight.hpp"

#include <optional>
#include <string>
#include <vector>

namespace spark3d::rocketry {

/// The part of its strength that a body tube should not exceed. 1.5 is a usual factor of safety.
inline constexpr double kSafeTubeShare = 1.0 / 1.5;

/// The tilt in the air that the tubes are checked for, in degrees. A sudden gust can cause it.
inline constexpr double kTubeLoadAngle = 5.0;

/// What a body tube stands before it buckles or is crushed.
struct TubeStrength {
    double force = 0.0;  ///< Along the axis, in newton.
    double moment = 0.0; ///< Bending, in newton meters.
};

/// Nothing for pieces that are not straight, and when the material's stiffness or strength is not
/// known.
///
/// From NASA SP-8007, "Buckling of Thin-Walled Circular Cylinders": 1968, equations 4 and 9, and
/// revision 2 of 2020, equations 8 to 10. These lie below most tests, because real tubes have small
/// dents. A thick tube is crushed before it buckles.
[[nodiscard]] std::optional<TubeStrength> StrengthOf(const BodySection& tube);

struct TubeCheck {
    std::string name;
    std::optional<TubeStrength> strength;
    /// The highest load in the flight as a part of the strength, with force and bending added up.
    /// 0 without a flight.
    double share = 0.0;
};

/// Every body tube, also those of side boosters, which are checked for the thrust of their own
/// motors only.
[[nodiscard]] std::vector<TubeCheck> CheckTubes(const RocketDesign& design);
/// The same with the flight that `EstimateVerticalFlight` gave for these motors and conditions.
///
/// Each cut through a tube carries what is in front of it: the drag, the weight and what it takes
/// to speed it up. At `kTubeLoadAngle` the air also bends the rocket, which turns freely. Left out:
/// the jerk of the parachute, landing, holes in the tube, wet cardboard and the swing of the whole
/// rocket under thrust.
[[nodiscard]] std::vector<TubeCheck> CheckTubes(const RocketDesign& design,
                                                const MotorPlan& motors,
                                                const VerticalFlight& flight,
                                                const LaunchConditions& conditions);

} // namespace spark3d::rocketry
