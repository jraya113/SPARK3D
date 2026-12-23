#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::rocketry {

struct ThrustPoint {
    double time = 0.0;
    double thrust = 0.0;
};

/// A commercial solid motor with its measured thrust.
struct Motor {
    std::string name;
    std::string manufacturer;
    double diameter = 0.0;
    double length = 0.0;
    double propellantMass = 0.0;
    double totalMass = 0.0;
    /// Seconds from burnout to the ejection charge that this motor is sold with.
    std::vector<double> delays;
    /// Rising times. The first is at 0 and the last has no thrust.
    std::vector<ThrustPoint> curve;

    [[nodiscard]] double BurnTime() const;
    [[nodiscard]] double Thrust(double time) const;
    /// Newton seconds up to a time.
    [[nodiscard]] double Impulse(double time) const;
    [[nodiscard]] double TotalImpulse() const;
    [[nodiscard]] double AverageThrust() const;
    [[nodiscard]] double PeakThrust() const;
    /// Weight left at a time. The propellant burns in step with the impulse.
    [[nodiscard]] double Mass(double time) const;
    /// The letter for the total impulse: "1/4A", "1/2A", "A" to "Z", then "AA" to "AZ".
    [[nodiscard]] std::string ImpulseClass() const;
};

/// "3-5-7" or "3,5,7". Letters such as "P" (plugged, no charge) give no delay.
[[nodiscard]] std::vector<double> ReadDelays(std::string_view text);

/// Puts the thrust curve in order and checks the numbers. Returns what is wrong, or nothing.
[[nodiscard]] std::string CompleteMotor(Motor& motor);

struct MotorFile {
    std::vector<Motor> motors;
    /// What could not be read, with the line where it is known. A bad motor does not stop the
    /// others in the same file.
    std::vector<std::string> problems;
};

/// Reads motors from the text of a RASP file (`.eng`).
[[nodiscard]] MotorFile ReadRaspMotors(std::string_view text);

/// Reads motors from the text of a RockSim file (`.rse`).
[[nodiscard]] MotorFile ReadRockSimMotors(std::string_view text);

} // namespace spark3d::rocketry
