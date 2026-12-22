#pragma once

#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/vertical_flight.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace spark3d::rocketry {

/// What a document remembers for flying its rocket. The motor comes along with its whole thrust
/// curve, so that the document also works where the motor file is not.
struct FlightSetup {
    double railLength = 1.0; ///< In meters.
    double siteHeight = 0.0; ///< Above sea level.
    double windSpeed = 0.0;
    double windFrom = 0.0; ///< Where the wind comes from. Directions are degrees clockwise from north.
    double railTilt = 0.0; ///< From straight up, in degrees.
    double railDirection = 0.0;
    /// Seconds from burnout to the ejection. Without it, the parachute opens at the highest point.
    std::optional<double> ejectionDelay;
    std::optional<Motor> motor;

    [[nodiscard]] LaunchConditions Conditions() const;
};

/// A text in the form of a RASP file, with the settings in its comments.
[[nodiscard]] std::string WriteFlightSetup(const FlightSetup& setup);
/// Takes the usual values for what is missing or can't be read.
[[nodiscard]] FlightSetup ReadFlightSetup(std::string_view text);

/// One motor as the text of a RASP file (`.eng`). Spaces in its name become underscores.
[[nodiscard]] std::string WriteRaspMotor(const Motor& motor);

} // namespace spark3d::rocketry
