#pragma once

#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/rocket_design.hpp"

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
    double railExitSpeed = 0.0;
    double maxSpeed = 0.0;
    double maxMach = 0.0;
    double maxAcceleration = 0.0;
    double burnTime = 0.0;
    double apogee = 0.0; ///< Above the launch site.
    double timeToApogee = 0.0;
    /// Body diameters between the centers of gravity and pressure, with the motor full.
    double marginAtLaunch = 0.0;

    /// Seconds from burnout to the highest point: the ejection delay to look for.
    [[nodiscard]] double IdealDelay() const { return timeToApogee - burnTime; }
};

/// A quick estimate without wind and without tilting, for comparing motors.
/// The design must have no `Problems()`.
[[nodiscard]] VerticalFlight EstimateVerticalFlight(const RocketDesign& design,
                                                    const Motor& motor,
                                                    const LaunchConditions& conditions = {});

} // namespace spark3d::rocketry
