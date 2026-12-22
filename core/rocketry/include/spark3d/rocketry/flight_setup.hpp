#pragma once

#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/vertical_flight.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::rocketry {

/// What a document remembers for flying its rocket. The motor comes along with its whole thrust
/// curve, so that the document also works where the motor file is not.
struct FlightSetup {
    /// A stage that drops off.
    struct Stage {
        std::optional<Motor> motor;
        double dropDelay = 0.0; ///< See `Booster`.
        double lightDelay = 0.0;
    };

    double railLength = 1.0; ///< In meters.
    double siteHeight = 0.0; ///< Above sea level.
    double windSpeed = 0.0;
    double windFrom = 0.0; ///< Where the wind comes from. Directions are degrees clockwise from north.
    double railTilt = 0.0; ///< From straight up, in degrees.
    double railDirection = 0.0;
    /// Seconds from burnout to the ejection. Without it, the parachute opens at the highest point.
    std::optional<double> ejectionDelay;
    std::optional<Motor> motor; ///< Of the top stage.
    std::vector<Stage> boosters; ///< From the front to the back.
    /// For the side boosters and pods, in the order of `RocketDesign::sides`. See `SideMotors`.
    std::vector<Stage> sides;

    /// The motor of a stage, counted from the nose. Nothing when none was chosen.
    [[nodiscard]] const Motor* MotorOf(int stage) const;
    /// The settings of a stage that drops off. `stage` is 1 or more.
    [[nodiscard]] Stage& BoosterOf(int stage);
    [[nodiscard]] Stage& SideOf(int side);
    /// Nothing when none was chosen.
    [[nodiscard]] const Motor* SideMotor(int side) const;
    /// The motors for a rocket with this many stages, or nothing while one is missing.
    [[nodiscard]] std::optional<MotorPlan> Plan(int stages) const;
    /// The same with the side boosters, which may go without a motor.
    [[nodiscard]] std::optional<MotorPlan> Plan(const RocketDesign& design) const;
    [[nodiscard]] LaunchConditions Conditions() const;
};

/// A text in the form of a RASP file, with the settings in its comments.
[[nodiscard]] std::string WriteFlightSetup(const FlightSetup& setup);
/// Takes the usual values for what is missing or can't be read.
[[nodiscard]] FlightSetup ReadFlightSetup(std::string_view text);

/// One motor as the text of a RASP file (`.eng`). Spaces in its name become underscores.
[[nodiscard]] std::string WriteRaspMotor(const Motor& motor);

} // namespace spark3d::rocketry
