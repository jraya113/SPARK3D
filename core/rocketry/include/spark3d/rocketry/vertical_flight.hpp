#pragma once

#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/rocket_design.hpp"
#include "spark3d/rocketry/staging.hpp"

#include <vector>

namespace spark3d::rocketry {

struct LaunchConditions {
    double railLength = 1.0;
    double siteHeight = 0.0; ///< Above sea level.
    double temperature = constants::kSeaLevelTemperature; ///< At sea level, in kelvin.
    double pressure = constants::kSeaLevelPressure;  ///< At sea level, in pascal.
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
    double burnTime = 0.0; ///< Until the motor of the top stage burns out, from the first ignition.
    double apogee = 0.0; ///< Above the launch site.
    double timeToApogee = 0.0;
    /// Body diameters between the centers of gravity and pressure, with the motor full.
    double marginAtLaunch = 0.0;

    struct Stage {
        StageTimes times;
        double dropHeight = 0.0; ///< Above the launch site. 0 for the top stage.
        /// When the stage has come to the back, in body diameters. For side boosters, when they have dropped off.
        double margin = 0.0;
    };
    std::vector<Stage> stages; ///< Counts from the nose.
    /// In the order of `RocketDesign::sides`. Pods that stay on have no drop height.
    std::vector<Stage> sides;
    std::vector<double> highestPressures; ///< In each phase of `StagedRocket`, in pascal.

    struct Moment {
        double time = 0.0;
        double height = 0.0; ///< Above the launch site.
        double speed = 0.0;
    };
    std::vector<Moment> moments; ///< Every hundredth of a second on the way up.

    /// Seconds from burnout to the highest point: the ejection delay to look for.
    [[nodiscard]] double IdealDelay() const { return timeToApogee - burnTime; }
};

/// A quick estimate without wind and without tilting, for comparing motors.
/// The design must have no `Problems()`, and as many stages as there are motors.
[[nodiscard]] VerticalFlight EstimateVerticalFlight(const RocketDesign& design,
                                                    const MotorPlan& motors,
                                                    const LaunchConditions& conditions = {});

} // namespace spark3d::rocketry
