#pragma once

#include "flight_units.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/rocketry/flight_setup.hpp"
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
#include "spark3d/rocketry/rocket_flight.hpp"
#endif

#include <QString>
#include <QStringList>

namespace spark3d::ui::desktop {

/// How much thicker than its tube a motor may be, in meters.
inline constexpr double kMotorPlay = 0.0005;

[[nodiscard]] QString Fixed(double value, int decimals);
/// A length of the rocket, in the unit of the document.
[[nodiscard]] QString RocketLength(double meters, document::LengthUnit unit, int decimals);

/// "Top stage", "Bottom stage" or the number between them, counted from the nose.
[[nodiscard]] QString StageName(const rocketry::RocketDesign& design, int stage);
/// The name of a group of side boosters and how many there are.
[[nodiscard]] QString SideName(const rocketry::RocketDesign& design, int side);
/// What keeps the motors from flying this rocket. Empty when all fit.
[[nodiscard]] QString MotorProblem(const rocketry::FlightSetup& setup, const rocketry::RocketDesign& design,
                                   document::LengthUnit unit);

/// Faster than this through the air, a parachute that opens can tear off. The rocket may be faster when
/// another one is open already, because that one holds it back.
inline constexpr double kFastOpening = 20.0;
inline constexpr double kFastLaterOpening = 30.0;

#ifdef SPARK3D_HAS_ROCKET_FLIGHT
/// What a flight in the wind has shown, one line for each thing.
[[nodiscard]] QStringList FlightLines(const rocketry::RocketFlight& flight, const rocketry::RocketLaunch& launch,
                                      const rocketry::RocketDesign& design, const rocketry::FlightSetup& setup,
                                      const FlightUnits& units);
#endif

} // namespace spark3d::ui::desktop
