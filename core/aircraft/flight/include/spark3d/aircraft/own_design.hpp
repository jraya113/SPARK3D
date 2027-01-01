#pragma once

#include "spark3d/aircraft/ready_designs.hpp"

#include <optional>
#include <string>
#include <vector>

namespace spark3d::aircraft {

/// What a user decides about a new drone. Everything else follows from it.
struct DroneSize {
    std::string name = "Drone";
    int motorCount = 4;        // Even, from 4 to 12
    double diagonalMm = 450.0; // From a motor to the one across
    bool motorInFront = false; // One arm points forward ("+") instead of between two ("X")
    double propellerMm = 254.0;
    int cells = 4;
    double capacityMah = 5000.0;
    double payloadKg = 0.2;      // A camera and so on, below the middle
    double thrustToWeight = 3.0; // At full throttle. The motors are chosen for it
    double pitchMm = 0.0;        // Of the propellers. 0 takes what is usual for their diameter
    int blades = 0;              // The same
    BatteryType battery = BatteryType::LiPo;
};

/// What a user decides about a new airplane with a wing, a tail behind it and a propeller in front.
struct AirplaneSize {
    std::string name = "Airplane";
    double spanMm = 1400.0;
    double rootChordMm = 220.0;
    double tipChordMm = 170.0;
    double sweepDeg = 2.0; // Of the leading edge
    double dihedralDeg = 4.0;
    std::string airfoil = "2412"; // Four NACA digits
    bool lowWing = false;
    double lengthMm = 1100.0; // From the nose to the end of the tail
    double bodyWidthMm = 75.0;
    double propellerMm = 254.0;
    int cells = 3;
    double capacityMah = 3000.0;
    double payloadKg = 0.1; // At the center of gravity
    double pitchMm = 0.0;   // Of the propeller. 0 takes what is usual for its diameter
    int blades = 0;         // The same
    BatteryType battery = BatteryType::LiPo;
};

/// Works out a drone that lifts its own weight: the frame, the motors and an estimate of every weight.
/// Returns the text of its design.json, see ReadyDesign::data.
[[nodiscard]] kernel::Result<std::string> NewDrone(const DroneSize& size);

/// Works out an airplane that is in balance: the tail and the fin, the motor, the usual speed, an
/// estimate of every weight, and the place of the battery. A tail that is too heavy gets a weight in
/// the nose.
[[nodiscard]] kernel::Result<std::string> NewAirplane(const AirplaneSize& size);

/// The numbers that a design was made from. Empty for a design that was not made by NewDrone.
[[nodiscard]] std::optional<DroneSize> DroneSizeOf(const std::string& data);
[[nodiscard]] std::optional<AirplaneSize> AirplaneSizeOf(const std::string& data);

/// The frame, the battery, the motors and the propellers of a design from NewDrone, in the axes of flight.
[[nodiscard]] kernel::Result<std::vector<NamedShape>> MakeDroneBodies(const DroneSize& size);

} // namespace spark3d::aircraft
