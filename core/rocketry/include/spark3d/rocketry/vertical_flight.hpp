#pragma once

#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/rocket_design.hpp"
#include "spark3d/rocketry/staging.hpp"

#include <vector>

namespace spark3d::rocketry {

struct LaunchConditions {
    double railLength = 1.0;
    double siteHeight = 0.0; ///< Above sea level.
    double temperature = 288.15; ///< At sea level, in kelvin.
    double pressure = 101325.0;  ///< At sea level, in pascal.
};

/// A straight flight up to the highest point.
struct VerticalFlight {
    bool liftsOff = false;
    /// It stops rising before its last stage lights. A real rocket points down by then, so the
    /// estimate ends there.
    bool turnsTooEarly = false;
    double railExitSpeed = 0.0;
    double maxSpeed = 0.0;
    double maxMach = 0.0;
    double maxAcceleration = 0.0;
    double burnTime = 0.0; ///< Until the last motor burns out, from the first ignition.
    double apogee = 0.0; ///< Above the launch site.
    double timeToApogee = 0.0;
    /// Body diameters between the centers of gravity and pressure, with the motor full.
    double marginAtLaunch = 0.0;

    struct Stage {
        StageTimes times;
        double dropHeight = 0.0; ///< Above the launch site. 0 for the top stage.
        double margin = 0.0;     ///< When the stage has come to the back, in body diameters.
        /// While the stage is at the back, in pascal.
        double highestPressure = 0.0;
    };
    std::vector<Stage> stages; ///< Counts from the nose.

    /// Seconds from burnout to the highest point: the ejection delay to look for.
    [[nodiscard]] double IdealDelay() const { return timeToApogee - burnTime; }
};

/// A quick estimate without wind and without tilting, for comparing motors.
/// The design must have no `Problems()`, and as many stages as there are motors.
[[nodiscard]] VerticalFlight EstimateVerticalFlight(const RocketDesign& design,
                                                    const MotorPlan& motors,
                                                    const LaunchConditions& conditions = {});

} // namespace spark3d::rocketry
