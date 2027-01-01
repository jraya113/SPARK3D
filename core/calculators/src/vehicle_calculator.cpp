// What the motors and the battery of a vehicle on wheels or tracks have to do.
#include "calculator_parts.hpp"

#include "spark3d/constants/physical_constants.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::calculators {

namespace {

constexpr double kGravity = constants::kRoundedGravity;
enum class Drive { Steered,   // Wheels that are steered
                   SkidWheels, // Turns because its left and right wheels have different speeds
                   Tracks };

/// Shares of the weight, as first values for a design.
struct Ground {
    double wheels = 0.0; // Rolling resistance
    double tracks = 0.0;
    double grip = 0.0;
    double sideways = 0.0; // Friction while turning on the spot
};
constexpr std::array kGrounds{
    Ground{0.015, 0.10, 0.7, 0.65}, // Hard floor
    Ground{0.04, 0.10, 0.6, 0.65},  // Firm dirt
    Ground{0.08, 0.10, 0.5, 0.9},   // Grass
    Ground{0.30, 0.15, 0.5, 0.65},  // Loose sand
};

Ground GroundOf(const In& in) {
    const auto place = static_cast<std::size_t>(in.Whole("ground"));
    return place < kGrounds.size() ? kGrounds[place] : Ground{in["rolling"], in["rolling"], in["grip"], in["sideways"]};
}

/// A motor with brushes at the voltage that it gets. Its speed falls and its current rises evenly with the torque.
struct Motor {
    double voltage = 0.0;
    double stallTorque = 0.0; // N mm
    double freeSpeed = 0.0;   // rpm
    double stallCurrent = 0.0;
    double freeCurrent = 0.0;

    [[nodiscard]] double SpeedAt(double torque) const { return freeSpeed * std::max(0.0, 1.0 - torque / stallTorque); }
    [[nodiscard]] double CurrentAt(double torque) const { return freeCurrent + (stallCurrent - freeCurrent) * std::min(1.0, torque / stallTorque); }
};

kernel::Result<Motor> MotorOf(const In& in) {
    using Made = kernel::Result<Motor>;
    const double rated = in["rated"];
    const double stall = in["stall_current"];
    const double free = in["free_current"];
    if (free >= stall) {
        return Made::Failure("The current without a load must be smaller than the one at standstill");
    }
    Motor motor;
    motor.voltage = in["battery"] * in["setting"] / 100.0;
    motor.freeCurrent = free;
    motor.stallCurrent = stall * motor.voltage / rated;
    if (motor.stallCurrent <= 1.01 * free) {
        return Made::Failure("The motors do not turn at so low a voltage");
    }
    // Without a load, the coil takes a little of the voltage. The rest drives the turning.
    motor.stallTorque = in["stall_torque"] * (motor.stallCurrent - free) / (stall - free);
    motor.freeSpeed = in["free_speed"] * (motor.voltage / rated - free / stall) / (1.0 - free / stall);
    return Made::Success(motor);
}

/// The steepest slope, in degrees, on which a pull of `share` times the weight is enough.
double SteepestSlope(double share, double rolling) {
    // share = sin(a) + rolling cos(a)
    const double most = std::hypot(1.0, rolling);
    if (share <= rolling) {
        return 0.0;
    }
    return share >= most ? 90.0 : std::min(90.0, (std::asin(share / most) - std::atan(rolling)) * 180.0 / kPi);
}

Outcome Vehicle(const Values& values) {
    const In in(values);
    const auto drive = static_cast<Drive>(in.Whole("drive"));
    const auto ground = GroundOf(in);
    const auto motor = MotorOf(in);
    if (!motor) {
        return Outcome::Failure(motor.error);
    }
    const auto& m = motor.value;
    const int motors = in.Whole("motors");
    if (drive != Drive::Steered && motors % 2 != 0) {
        return Outcome::Failure("It turns with its left and right motors, so it needs an even number of them");
    }
    const double weight = in["mass"] * kGravity;
    const double slope = in["slope"] * kPi / 180.0;
    const double rolling = drive == Drive::Tracks ? ground.tracks : ground.wheels;
    const double gears = in["gears"] * in["efficiency"] / 100.0;
    const double perForce = 0.5 * in["diameter"] / (motors * gears); // N mm of each motor for each N at the ground
    const double level = weight * rolling;
    const double uphill = weight * (std::sin(slope) + rolling * std::cos(slope));
    const double starting = uphill + in["mass"] * in["acceleration"];
    const double wanted = in["wanted"];

    Answer a;
    a.outputs = {Out("Force to drive uphill", uphill, "N"), Out("Torque of each motor, uphill", uphill * perForce, "N mm"),
                 Out("Torque of each motor, starting uphill", starting * perForce, "N mm"), Out("Torque that each motor has, at standstill", m.stallTorque, "N mm"),
                 Safety("Safety of the torque, starting uphill", m.stallTorque / (starting * perForce), wanted)};
    const double driven = drive == Drive::Tracks ? 1.0 : in["driven"] / 100.0;
    a.outputs.push_back(Safety("Safety of the grip, starting uphill", ground.grip * driven * weight * std::cos(slope) / starting, 1.0));
    a.outputs.push_back(Out("Steepest slope for the motors, with the wanted safety", SteepestSlope(m.stallTorque / (wanted * perForce * weight), rolling), "\u00B0"));
    // While it drives, the grip also shrinks with the slope: grip cos(a) = sin(a) + rolling cos(a).
    a.outputs.push_back(Out("Steepest slope for the grip", std::atan(std::max(0.0, ground.grip * driven - rolling)) * 180.0 / kPi, "\u00B0"));
    if (drive != Drive::Steered) {
        // Tracks press evenly along their length, wheels only at its ends.
        const double lever = (drive == Drive::Tracks ? 0.25 : 0.5) * in["length"] / in["track"];
        const double turning = weight * (0.5 * rolling + ground.sideways * lever) * 2.0 * perForce; // One side has half of the motors
        a.outputs.push_back(Out("Torque of each motor, turning on the spot", turning, "N mm"));
        a.outputs.push_back(Safety("Safety of the torque, turning on the spot", m.stallTorque / turning, wanted));
    }

    const double charge = in["battery"] * in["capacity"] / 1000.0 * in["usable"] / 100.0; // W h
    double hottest = 0.0;
    for (const bool isUphill : {false, true}) {
        const double torque = (isUphill ? uphill : level) * perForce;
        const std::string where = isUphill ? ", uphill" : ", level";
        if (torque >= m.stallTorque) {
            a.outputs.push_back({"Speed" + where, 0.0, {}, Verdict::Bad, "Does not move"});
            continue;
        }
        const double speed = kPi * in["diameter"] * m.SpeedAt(torque) / in["gears"] / 60000.0;
        const double power = motors * m.voltage * m.CurrentAt(torque) + in["others"];
        const double hours = charge / power;
        a.outputs.push_back(Out("Speed" + where, speed, "m/s"));
        a.outputs.push_back(Out("Current of each motor" + where, m.CurrentAt(torque), "A"));
        a.outputs.push_back(Out("Power from the battery" + where, power, "W"));
        a.outputs.push_back(Out("Running time" + where, 60.0 * hours, "min"));
        a.outputs.push_back(Out("Distance" + where, 3.6 * speed * hours, "km"));
        hottest = std::max(hottest, torque / m.stallTorque);
    }
    a.outputs.push_back(Out("Current of a motor that is held still", m.stallCurrent, "A"));

    if (hottest > 1.0 / 3.0) {
        a.notes.push_back("The motors give more than a third of their largest torque for a long time. Small ones get too hot then.");
    }
    if (m.voltage > 1.25 * in["rated"]) {
        a.notes.push_back("The motors get much more than their voltage. Lower the largest speed setting.");
    }
    a.notes.push_back("The speed controller and the battery must stand the current of motors that are held still.");
    if (slope > 0.0) {
        a.notes.push_back("Check apart from this that it does not tip over on the slope.");
    }
    a.notes.push_back("Small wheels and printed tracks roll harder than the usual values say. Pull the vehicle with a spring scale: force / weight is its rolling resistance.");
    return Outcome::Success(std::move(a));
}

std::vector<Input> VehicleInputs() {
    const int own = static_cast<int>(kGrounds.size());
    auto mass = Tip(Number("mass", "Mass, ready to drive", "kg", 1.0, 1.0e-4, 1.0e6, Source::Mass), "With the battery and the load. At first, this is the mass of the model, if it has one");
    return {Choice("drive", "Drive", {"Wheels, steered", "Wheels, turns like a tank", "Tracks"}), std::move(mass),
            Tip(Number("diameter", "Wheel diameter", "mm", 65.0, kLeastLength, 1.0e5, Source::FaceDiameter),
                "For a track, the drive diameter that the Track command shows: teeth x length of a link / pi. Click a round face to take its diameter"),
            Number("slope", "Slope", "\u00B0", 20.0, 0.0, 60.0), Tip(Number("acceleration", "Starts with", "m/s\u00B2", 0.5, 0.0, 50.0), "0.5 is gentle, 2 is quick"),
            Choice("ground", "Ground", {"Hard floor or asphalt", "Firm dirt", "Grass", "Loose sand", "Own values"}),
            When(Tip(Number("rolling", "Rolling resistance", "", 0.05, 0.0, 2.0), "The force that pulls it on level ground / its weight"), "ground", {own}),
            When(Tip(Number("grip", "Grip", "", 0.6, 0.01, 3.0), "The force at which the wheels slip / the weight on them"), "ground", {own}),
            When(Tip(Number("sideways", "Friction sideways", "", 0.65, 0.01, 3.0), "Counts when it turns on the spot"), "ground", {own}),
            When(Tip(Number("driven", "Weight on driven wheels", "%", 100.0, 1.0, 100.0), "100 when all wheels are driven"), "drive", {0, 1}),
            When(Tip(Number("length", "Length on the ground", "mm", 120.0, kLeastLength), "From the first to the last axle"), "drive", {1, 2}),
            When(Tip(Number("track", "Between left and right", "mm", 150.0, kLeastLength), "From the middle of the left wheels or track to the middle of the right"), "drive", {1, 2}),
            Number("motors", "Motors that drive", "", 4.0, 1.0, 100.0), Tip(Number("rated", "Motor: voltage", "V", 6.0, 0.1, 2000.0), "At which the next four values were measured"),
            Tip(Number("stall_torque", "Motor: torque at standstill", "N mm", 150.0, 1.0e-4), "Of a gear motor, after its gears. 1 kg cm is 98 N mm, and 1 oz in is 7.1 N mm"),
            Number("free_speed", "Motor: speed without a load", "rpm", 150.0, 1.0e-3), Number("stall_current", "Motor: current at standstill", "A", 1.0, 1.0e-4),
            Number("free_current", "Motor: current without a load", "A", 0.06, 0.0),
            Tip(Number("gears", "More gears, ratio", "", 1.0, 0.01, 10000.0), "Turns of the motor for each turn of the wheel, such as by a belt. 1 when the wheel sits on the gear motor"),
            Tip(Number("efficiency", "Efficiency of these gears", "%", 90.0, 1.0, 100.0), "Also of the bearings. What tracks lose counts as rolling resistance"), Number("battery", "Battery: voltage", "V", 7.4, 0.1, 2000.0),
            Number("capacity", "Battery: capacity", "mAh", 2200.0, 0.1), Tip(Number("usable", "Battery: share that is used", "%", 80.0, 1.0, 100.0), "Lithium batteries last longer when a fifth stays in them"),
            Tip(Number("setting", "Largest speed setting", "%", 80.0, 1.0, 100.0), "The share of the battery's voltage that the speed controller gives the motors"),
            Tip(Number("others", "Power of everything else", "W", 1.5, 0.0), "Receiver, lights, camera and servos"), Wanted(2.0)};
}

} // namespace

std::vector<Calculator> VehicleCalculators() {
    return {{"vehicle", "Ground Vehicle", "Torque, speed, slopes and running time of a vehicle on wheels or tracks.",
             "  Force uphill = m g (sin a + rolling cos a), starting: + m a\n"
             "  Motor: speed = free speed (1 - T / stall torque), current = free current + (stall - free current) T / stall torque\n"
             "  Turning on the spot, for each side: W (rolling / 2 + sideways L / (4 B)) with tracks, L / (2 B) with wheels (Wong, Theory of Ground Vehicles)\n"
             "  Running time = voltage x capacity x share / power\n"
             "  Rolling resistance of wheels: 0.015, 0.04, 0.08 and 0.3 on hard floor, dirt, grass and sand, as car tires. Tracks: 0.1, on sand 0.15. "
             "Grip: 0.7, 0.6, 0.5 and 0.5. Sideways: 0.65, on grass 0.9. These are careful first values.",
             VehicleInputs(), Vehicle}};
}

} // namespace spark3d::calculators
