#pragma once

#include "spark3d/aircraft/electric_drive.hpp"
#include "spark3d/aircraft/multirotor.hpp"
#include "spark3d/flight/flight_engine.hpp"

#include <functional>
#include <string>
#include <vector>

namespace spark3d::aircraft {

/// A drone that is ready to fly. Positions are in mm in the axes of its motors: X forward, Y to the
/// left and Z up. All propellers push up.
struct Multirotor {
    std::vector<MotorPlace> motors; // As many as the drive has
    ElectricDrive drive;
    double massKg = 1.0;
    kernel::Vec3 centerOfGravity{};
    flight::Inertia inertia{};        // Around the center of gravity
    double rotorInertiaKgM2 = 6.0e-5; // Of one propeller and the turning part of its motor
    double bodyDragMm2 = 10000.0;     // Drag coefficient * area, from any side
    double otherPowerW = 0.0;         // Flight controller, camera and so on
};

/// The throttle of each motor, from 0 to 1. Missing ones are 0.
using MultirotorPilot = std::function<std::vector<double>(const flight::FlightSample&)>;

struct MultirotorTarget {
    kernel::Vec3 position{}; // In m: north, west and up from the ground below the start
    double headingDeg = 0.0; // Clockwise from north
};

struct AutopilotLimits {
    double speedMs = 8.0; // Sideways
    double climbMs = 3.0; // And sinking
    double tiltDeg = 30.0;
};

/// Decides where to go at a moment of the flight.
using MultirotorRoute = std::function<MultirotorTarget(const flight::FlightSample&)>;

/// A flight controller that flies the drone to where the route says and holds it there. It adapts to
/// the size of the drone by itself. Use a new one for each flight, because it learns the wind. Fails
/// when the motors can't lift or steer the drone.
[[nodiscard]] kernel::Result<MultirotorPilot> MakeAutopilot(const Multirotor& drone, MultirotorRoute route,
                                                            const AutopilotLimits& limits = {});

/// What the motors and the battery did at a moment of the flight.
struct DriveSample {
    double time = 0.0;
    std::vector<double> turnsPerMinute; // Of each motor
    double batteryVoltage = 0.0;
    double batteryCurrentA = 0.0;
    double usedMah = 0.0;
};

struct MultirotorFlight {
    flight::FlightRecord record;
    std::vector<DriveSample> drive; // One for each sample of the record but the last
    std::string problem;            // Why the flight ended early. Empty when it did not
};

/// Flies from the start for some seconds. At the start the propellers turn as fast as for hovering. The
/// motors stop when the usable part of the battery is used up.
///
/// Every motor has its own speed, and all share the voltage of the battery. Left out are the extra lift
/// and drag of propellers that move sideways, and the turbulence of a fast descent.
[[nodiscard]] kernel::Result<MultirotorFlight> FlyMultirotor(const Multirotor& drone, const flight::FlightStart& start,
                                                             double seconds, const MultirotorPilot& pilot);

} // namespace spark3d::aircraft
