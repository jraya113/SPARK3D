#pragma once

#include "spark3d/aircraft/aerodynamics.hpp"
#include "spark3d/aircraft/electric_drive.hpp"
#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/flight/flight_engine.hpp"

#include <cstddef>
#include <functional>
#include <vector>

namespace spark3d::aircraft {

/// An airplane that is ready to fly. Positions are in mm in the axes of the wings: X backwards, Y to
/// the right and Z up.
struct Airplane {
    Aerodynamics air;
    double massKg = 1.0;
    kernel::Vec3 centerOfGravity{};
    flight::Inertia inertia{};    // Around the center of gravity
    double bodyDragMm2 = 0.0;     // Of the fuselage and the landing gear: drag coefficient * front area
    ElectricDrive drive;          // Pushes forward along X
    kernel::Vec3 propeller{};     // Where it pushes
    std::size_t pitchControl = 0; // Which of the control surfaces is the elevator
    double otherPowerW = 0.0;     // Receiver, servos, camera and so on
};

/// Steady flight without turning.
struct Trim {
    double angleOfAttackDeg = 0.0;
    double elevatorDeg = 0.0; // Down is positive
    double thrustN = 0.0;
    double throttle = 0.0; // 0 to 1
    DriveState drive;
};

/// Finds how to fly level at this speed. Fails when the airplane would stall, when the motor is too
/// weak, or when the elevator would have to turn more than 25 degrees.
[[nodiscard]] kernel::Result<Trim> FindTrim(const Airplane& airplane, double speedMs, double airDensity = constants::kSeaLevelAirDensity);

/// The airplane for JSBSim, without the propeller. The property "controls/surface-<n>-deg" turns control
/// surface n. Past the stall the forces are only a rough estimate.
[[nodiscard]] kernel::Result<flight::Vehicle> MakeVehicle(const Airplane& airplane);

struct AirplaneControls {
    double throttle = 0.0;
    std::vector<double> surfacesDeg; // In the order of the control surfaces. Missing ones are 0
};

/// Decides what to do at a moment of the flight.
using Pilot = std::function<AirplaneControls(const flight::FlightSample&)>;

struct AirplaneTarget {
    double heightM = 50.0;   // Above the ground
    double headingDeg = 0.0; // Clockwise from north
    double speedMs = 13.0;   // Through the air
    double bankDeg = 0.0;    // For a steady turn, right side down. The heading corrects it
};

/// Decides where to go at a moment of the flight.
using AirplaneRoute = std::function<AirplaneTarget(const flight::FlightSample&)>;

/// An autopilot that holds the height, heading and speed that the route asks for. It works out its own
/// settings from the airflow and the masses. Use a new one for each flight. Fails without ailerons.
[[nodiscard]] kernel::Result<Pilot> MakeAirplaneAutopilot(const Airplane& airplane, const Trim& trim,
                                                          double trimSpeedMs, AirplaneRoute route);

/// Flies from the start for some seconds. The battery empties on the way, and the motor stops when its
/// usable part is used up. Without a pilot the controls stay as `trim` says.
[[nodiscard]] kernel::Result<flight::Flight> FlyAirplane(const Airplane& airplane, const flight::FlightStart& start,
                                                         double seconds, const Trim& trim, const Pilot& pilot = {});

} // namespace spark3d::aircraft
