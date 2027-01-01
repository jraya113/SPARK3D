#pragma once

#include "spark3d/flight/flight_record.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/recovery.hpp"
#include "spark3d/rocketry/rocket_design.hpp"
#include "spark3d/rocketry/staging.hpp"
#include "spark3d/rocketry/vertical_flight.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::rocketry {

/// The launch day. Directions are clockwise from north, in degrees.
struct RocketLaunch {
    LaunchConditions site;
    double railTilt = 0.0;      ///< From straight up, in degrees.
    double railDirection = 0.0; ///< Where the rail leans to.
    double windSpeed = 0.0;
    double windFrom = 0.0; ///< Where the wind comes from, as in a weather report.
    /// Seconds from the burnout of the top stage to the ejection charge. Without it, the charge fires at the highest point.
    std::optional<double> ejectionDelay;
    std::vector<Parachute> parachutes; ///< Without one, the rocket falls.
    double longestTime = 1200.0; ///< Ends the calculation, in seconds.
    double dragFactor = 1.0; ///< Changes the calculated drag of the rocket itself.
};

/// A flight of the top stage from the pad to the ground. What drops off is not followed. Times count from ignition, and heights and distances from
/// where the rocket stood.
struct RocketFlight {
    bool liftsOff = false;
    double railExitTime = 0.0;
    double railExitSpeed = 0.0;
    double burnoutTime = 0.0; ///< Of the top stage.
    double maxSpeed = 0.0;
    double maxMach = 0.0;
    double apogeeTime = 0.0;
    double apogee = 0.0;
    /// Degrees between the rocket and the air that meets it, at most, from the rail to near the top.
    double maxAngleOfAttack = 0.0;
    /// When each stage drops off and how high it is then, counted from the nose. The top stage has
    /// none, and neither has a stage that came down before.
    std::vector<std::optional<std::pair<double, double>>> drops;
    /// The same for the side boosters. Pods that stay on have none.
    std::vector<std::optional<std::pair<double, double>>> sideDrops;
    struct Opening {
        double time = 0.0;
        double height = 0.0;
        double speed = 0.0; ///< Through the air
    };
    /// When each parachute of the launch opens. Nothing for one that stays closed until the ground.
    std::vector<std::optional<Opening>> openings;
    std::optional<double> landingTime;
    /// Without a parachute this can be far too low: a rocket that rises exactly straight in still
    /// air may come down flat instead of nose first. Don't take it for a safe landing.
    double landingSpeed = 0.0;
    double landingNorth = 0.0;
    double landingEast = 0.0;
    /// The whole flight, for playback and graphs. The vehicle's X axis points to the nose.
    flight::FlightRecord record;
    std::string problem; ///< Why the flight ended early.

    [[nodiscard]] double LandingDistance() const;
    /// True when there are parachutes and all of them open before the ground.
    [[nodiscard]] bool HaveAllOpened() const;
};

/// Flies the rocket in all directions with JSBSim. The rail is calculated apart, because JSBSim
/// has none. The design must have no `Problems()`, and as many stages and sides as there are
/// motors, which must fit.
[[nodiscard]] kernel::Result<RocketFlight> FlyRocket(const RocketDesign& design, const MotorPlan& motors,
                                                     const RocketLaunch& launch);

} // namespace spark3d::rocketry
