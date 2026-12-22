#pragma once

#include "spark3d/rocketry/rocket_design.hpp"
#include "spark3d/rocketry/staging.hpp"
#include "spark3d/rocketry/vertical_flight.hpp"

#include <optional>
#include <string>
#include <vector>

namespace spark3d::rocketry {

/// The part of the flutter speed that a fin should not exceed. The report below suggests it.
inline constexpr double kSafeFlutterShare = 0.8;

/// The dynamic pressure in pascal at which a fin starts to swing and twist by itself, which breaks
/// it within moments. Nothing when the stiffness of its material is not known.
///
/// From D. J. Martin, "Summary of Flutter Experiences as a Guide to the Preliminary Design of
/// Lifting Surfaces on Missiles", NACA TN 4197, 1958, equation 18. It is an estimate for fins with
/// the balance point near half their chord, and leaves out how firmly they are glued on.
[[nodiscard]] std::optional<double> FlutterPressure(const FinSet& fins);

/// The force in newton that pushes one fin to the side while the air comes at `angle` in radians to
/// it. By Diederich's formula, as in Barrowman's method, for a fin without sweep, which gets a
/// little more force than one with sweep. `bodyRadius` is that of the body it stands on.
[[nodiscard]] double FinSideForce(const FinSet& fins, double bodyRadius, double pressure, double mach, double angle);

struct FinCheck {
    std::string name;
    std::optional<double> flutterSpeed; ///< At the launch site, in m/s.
    /// The highest speed in the flight as a part of the flutter speed there. 0 without a flight.
    double share = 0.0;
    double highestPressure = 0.0; ///< The highest dynamic pressure in the flight, in pascal.
};

/// Every set of fins, also those of side boosters.
[[nodiscard]] std::vector<FinCheck> CheckFins(const RocketDesign& design, const LaunchConditions& conditions = {});
/// The same with the flight that `EstimateVerticalFlight` gave for these motors and conditions.
[[nodiscard]] std::vector<FinCheck> CheckFins(const RocketDesign& design,
                                              const MotorPlan& motors,
                                              const VerticalFlight& flight,
                                              const LaunchConditions& conditions);

} // namespace spark3d::rocketry
