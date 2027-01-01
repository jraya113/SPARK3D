#include "spark3d/aircraft/multirotor_flight.hpp"

#include "spark3d/constants/physical_constants.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

namespace spark3d::aircraft {

namespace {

using flight::FlightSample;
using kernel::Result;
using kernel::Vec3;

constexpr double kPi = std::numbers::pi;
constexpr double kRadians = kPi / 180.0;
constexpr double kGravity = constants::kStandardGravity;
constexpr double kSampleSeconds = 0.02;

Vec3 Plus(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Times(const Vec3& a, double f) { return {a.x * f, a.y * f, a.z * f}; }
double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

/// From the center of gravity to a motor, in m.
Vec3 Arm(const Multirotor& drone, const MotorPlace& motor) {
    return Times(Plus(motor.at, Times(drone.centerOfGravity, -1.0)), 1.0e-3);
}

std::string Problem(const Multirotor& d) {
    if (d.motors.size() < 4) {
        return "A drone needs four motors or more to steer";
    }
    if (d.motors.size() != static_cast<std::size_t>(std::max(d.drive.motorCount, 0))) {
        return "The drive must have as many motors as the frame";
    }
    if (!(d.massKg > 0.0) || !std::isfinite(d.massKg)) {
        return "The drone needs a mass larger than 0";
    }
    if (!(d.inertia.xx > 0.0) || !(d.inertia.yy > 0.0) || !(d.inertia.zz > 0.0)) {
        return "The drone needs moments of inertia larger than 0";
    }
    if (!(d.rotorInertiaKgM2 > 0.0) || !std::isfinite(d.rotorInertiaKgM2)) {
        return "The propellers need a moment of inertia larger than 0";
    }
    if (!(d.bodyDragMm2 >= 0.0) || !std::isfinite(d.bodyDragMm2)) {
        return "The drag of the drone can't be negative";
    }
    return {};
}

/// Newton metres per ampere, which is also volts per radian per second.
double TorquePerAmpere(const Motor& motor) { return 60.0 / (2.0 * kPi * motor.turnsPerVolt); }

/// How fast the motors turn, and what they take from the battery.
class Rotors {
public:
    Rotors(const Multirotor& drone, double turnsPerMinute)
        : drone_(drone), speeds_(drone.motors.size(), turnsPerMinute * 2.0 * kPi / 60.0) {}

    /// Moves on by one step and gives the force and the moment on the drone. `air` is its speed through the
    /// air, in its own axes.
    std::pair<Vec3, Vec3> Step(const std::vector<double>& throttles, const Vec3& air, const Vec3& turnRate,
                               double density, double seconds) {
        const Motor& motor = drone_.drive.motor;
        const Battery& battery = drone_.drive.battery;
        const double k = TorquePerAmpere(motor);
        const double diameter = drone_.drive.propeller.diameterMm * 1.0e-3;
        const double full = battery.cells * battery.cellVoltage;
        const bool empty = usedMah_ >= battery.capacityMah * battery.usablePart;
        const auto throttle = [&](std::size_t i) {
            return empty || i >= throttles.size() || !(throttles[i] > 0.0) ? 0.0 : std::min(throttles[i], 1.0);
        };

        // Each motor takes (throttle * voltage - k * speed) / resistance for the `throttle` part of the
        // time, and the voltage sinks by the sum of that. Solved for the voltage.
        const double otherCurrent = empty ? 0.0 : drone_.otherPowerW / full;
        double top = full - battery.resistanceOhm * otherCurrent;
        double bottom = 1.0;
        for (std::size_t i = 0; i < speeds_.size(); ++i) {
            top += battery.resistanceOhm * throttle(i) * k * speeds_[i] / motor.resistanceOhm;
            bottom += battery.resistanceOhm * throttle(i) * throttle(i) / motor.resistanceOhm;
        }
        voltage_ = top / bottom;
        current_ = otherCurrent;

        Vec3 force{};
        Vec3 moment{};
        for (std::size_t i = 0; i < speeds_.size(); ++i) {
            const Vec3 arm = Arm(drone_, drone_.motors[i]);
            const double upward = Plus(air, Cross(turnRate, arm)).z;
            double& speed = speeds_[i];
            const double turns = speed / (2.0 * kPi);
            const PropellerPoint p =
                PropellerAt(drone_.drive.propeller, turns > 1.0e-3 ? upward / (turns * diameter) : 0.0);
            const double thrust = p.thrustCoefficient * density * turns * turns * std::pow(diameter, 4);
            const double drag = p.powerCoefficient * density * turns * turns * std::pow(diameter, 5) / (2.0 * kPi);
            // A motor without throttle is switched off and only rubs.
            const bool on = throttle(i) > 0.0;
            const double amperes = on ? (throttle(i) * voltage_ - k * speed) / motor.resistanceOhm : 0.0;
            current_ += throttle(i) * amperes;
            const double pull = k * (amperes - motor.noLoadCurrentA);
            // Looks ahead to the end of the step, so that light propellers don't swing.
            const double brake = (on ? k * k / motor.resistanceOhm : 0.0) + (speed > 0.0 ? 2.0 * drag / speed : 0.0);
            const double before = speed;
            speed = std::max(0.0, speed + (pull - drag) / (drone_.rotorInertiaKgM2 / seconds + brake));
            // The motor pushes back on the drone by what it gives the propeller.
            const double reaction = drag + drone_.rotorInertiaKgM2 * (speed - before) / seconds;

            force.z += thrust;
            moment = Plus(moment, Cross(arm, {0.0, 0.0, thrust}));
            moment.z += drone_.motors[i].clockwise ? reaction : -reaction;
        }
        usedMah_ += current_ * seconds / 3.6;
        force = Plus(force, Times(air, -0.5 * density * Length(air) * drone_.bodyDragMm2 * 1.0e-6));
        return {force, moment};
    }

    [[nodiscard]] DriveSample Sample(double time) const {
        DriveSample out;
        out.time = time;
        for (const double speed : speeds_) {
            out.turnsPerMinute.push_back(speed * 60.0 / (2.0 * kPi));
        }
        out.batteryVoltage = voltage_;
        out.batteryCurrentA = current_;
        out.usedMah = usedMah_;
        return out;
    }

private:
    const Multirotor& drone_;
    std::vector<double> speeds_; // Radians per second
    double voltage_ = 0.0;
    double current_ = 0.0;
    double usedMah_ = 0.0;
};

/// For each motor, how much thrust it adds for 1 N of lift and for 1 N * m of turning moment around X, Y
/// and Z, with the least effort. Empty when the motors can't do all of these.
std::vector<std::array<double, 4>> Mix(const Multirotor& drone, double torquePerThrust) {
    constexpr std::size_t n = 4;
    std::vector<std::array<double, n>> does; // What 1 N of each motor does, in similar sizes
    double size = 0.0;
    for (const MotorPlace& m : drone.motors) {
        size = std::max(size, Length(Arm(drone, m)));
    }
    const std::array<double, n> unit{1.0, 1.0 / size, 1.0 / size, 1.0 / torquePerThrust};
    for (const MotorPlace& m : drone.motors) {
        const Vec3 arm = Arm(drone, m);
        does.push_back({1.0, arm.y * unit[1], -arm.x * unit[2], m.clockwise ? 1.0 : -1.0});
    }
    // Inverse of does * does^T by elimination
    std::array<std::array<double, 2 * n>, n> a{};
    for (std::size_t r = 0; r < n; ++r) {
        a[r][n + r] = 1.0;
        for (std::size_t c = 0; c < n; ++c) {
            for (const auto& motor : does) {
                a[r][c] += motor[r] * motor[c];
            }
        }
    }
    for (std::size_t p = 0; p < n; ++p) {
        std::size_t best = p;
        for (std::size_t r = p + 1; r < n; ++r) {
            best = std::abs(a[r][p]) > std::abs(a[best][p]) ? r : best;
        }
        std::swap(a[p], a[best]);
        if (!(std::abs(a[p][p]) > 1.0e-3)) {
            return {};
        }
        const double pivot = a[p][p];
        for (double& value : a[p]) {
            value /= pivot;
        }
        for (std::size_t r = 0; r < n; ++r) {
            const double factor = a[r][p];
            for (std::size_t c = 0; r != p && c < 2 * n; ++c) {
                a[r][c] -= factor * a[p][c];
            }
        }
    }
    std::vector<std::array<double, n>> out;
    for (const auto& motor : does) {
        std::array<double, n> share{};
        for (std::size_t c = 0; c < n; ++c) {
            for (std::size_t r = 0; r < n; ++r) {
                share[c] += motor[r] * a[r][n + c] * unit[c];
            }
        }
        out.push_back(share);
    }
    return out;
}

class Autopilot {
public:
    Autopilot(const Multirotor& drone, MultirotorRoute route, const AutopilotLimits& limits,
              std::vector<std::array<double, 4>> mix, std::vector<double> thrusts, double motorSeconds)
        : drone_(drone),
          route_(std::move(route)),
          limits_(limits),
          mix_(std::move(mix)),
          thrusts_(std::move(thrusts)),
          // The motors must follow well within one swing of the drone.
          turnGain_(std::min(0.4 / motorSeconds, 15.0)),
          speedGain_(0.3 * turnGain_),
          placeGain_(0.35 * speedGain_) {}

    std::vector<double> operator()(const FlightSample& now) {
        const double seconds = std::clamp(now.time - lastTime_, 0.0, 0.1);
        lastTime_ = now.time;
        const MultirotorTarget target = route_(now);

        // Where to go: distance gives a speed, and the speed that is missing gives a push.
        Vec3 speed = Times(Plus(target.position, Times(now.position, -1.0)), placeGain_);
        const double sideways = std::hypot(speed.x, speed.y);
        const bool far = sideways > limits_.speedMs || std::abs(speed.z) > limits_.climbMs;
        if (sideways > limits_.speedMs) {
            speed.x *= limits_.speedMs / sideways;
            speed.y *= limits_.speedMs / sideways;
        }
        speed.z = std::clamp(speed.z, -limits_.climbMs, limits_.climbMs);
        const Vec3 missing = Plus(speed, Times(now.velocity, -1.0));
        if (!far) {
            steady_ = Plus(steady_, Times(missing, 0.25 * speedGain_ * speedGain_ * seconds));
            steady_ = {std::clamp(steady_.x, -kGravity, kGravity), std::clamp(steady_.y, -kGravity, kGravity),
                       std::clamp(steady_.z, -0.5 * kGravity, 0.5 * kGravity)};
        }
        Vec3 push = Plus(Times(missing, speedGain_), steady_);
        push.z = std::max(push.z + kGravity, 0.3 * kGravity);
        const double most = push.z * std::tan(limits_.tiltDeg * kRadians);
        if (const double side = std::hypot(push.x, push.y); side > most) {
            push.x *= most / side;
            push.y *= most / side;
        }

        // How to stand: the propellers along the push, and the nose toward the heading.
        const std::array<Vec3, 3> axes{Rotate(now.attitude, {1, 0, 0}), Rotate(now.attitude, {0, 1, 0}),
                                       Rotate(now.attitude, {0, 0, 1})};
        const double heading = std::atan2(-axes[0].y, axes[0].x);
        const double turn = std::remainder(target.headingDeg * kRadians - heading, 2.0 * kPi);
        const double nose = heading + std::clamp(turn, -0.5, 0.5);
        std::array<Vec3, 3> wanted;
        wanted[2] = Times(push, 1.0 / Length(push));
        wanted[1] = Cross(wanted[2], {std::cos(nose), -std::sin(nose), 0.0});
        wanted[1] = Times(wanted[1], 1.0 / Length(wanted[1]));
        wanted[0] = Cross(wanted[1], wanted[2]);
        Vec3 off{};
        for (std::size_t i = 0; i < 3; ++i) {
            off = Plus(off, Times(Cross(axes[i], wanted[i]), 0.5));
        }

        const auto moment = [&](std::size_t axis, double inertia, double rate, double gain) {
            return inertia * (gain * gain * Dot(off, axes[axis]) - 2.0 * gain * rate);
        };
        const double roll = moment(0, drone_.inertia.xx, now.turnRate.x, turnGain_);
        const double pitch = moment(1, drone_.inertia.yy, now.turnRate.y, turnGain_);
        const double yaw = moment(2, drone_.inertia.zz, now.turnRate.z, 0.4 * turnGain_);
        const double lift = drone_.massKg * std::max(Dot(push, axes[2]), 0.0);

        // Staying level matters more than the heading when the motors can't do both.
        std::vector<double> forces(mix_.size(), 0.0);
        const auto add = [&](auto part) {
            double share = 1.0;
            for (std::size_t i = 0; i < forces.size(); ++i) {
                const double more = part(mix_[i]);
                const double room = more > 0.0 ? thrusts_.back() - forces[i] : -forces[i];
                if (more != 0.0) {
                    share = std::min(share, std::max(room / more, 0.0));
                }
            }
            for (std::size_t i = 0; i < forces.size(); ++i) {
                forces[i] += share * part(mix_[i]);
            }
        };
        const double liftLimit = 0.9 * thrusts_.back() * static_cast<double>(forces.size());
        add([&](const auto& m) { return m[0] * std::min(lift, liftLimit); });
        add([&](const auto& m) { return m[1] * roll + m[2] * pitch; });
        add([&](const auto& m) { return m[3] * yaw; });

        std::vector<double> throttles;
        for (const double force : forces) {
            throttles.push_back(ThrottleFor(force));
        }
        return throttles;
    }

private:
    [[nodiscard]] double ThrottleFor(double thrust) const {
        const auto next = std::upper_bound(thrusts_.begin(), thrusts_.end(), thrust);
        const double steps = static_cast<double>(thrusts_.size() - 1);
        if (next == thrusts_.end()) {
            return 1.0;
        }
        if (next == thrusts_.begin()) {
            return 0.0;
        }
        const double below = *(next - 1);
        return (static_cast<double>(next - thrusts_.begin() - 1) + (thrust - below) / (*next - below)) / steps;
    }

    Multirotor drone_;
    MultirotorRoute route_;
    AutopilotLimits limits_;
    std::vector<std::array<double, 4>> mix_;
    std::vector<double> thrusts_; // Of one motor, at evenly growing throttles
    double turnGain_;             // Per second, like the two below
    double speedGain_;
    double placeGain_;
    double lastTime_ = 0.0;
    Vec3 steady_{}; // Against wind and small errors
};

} // namespace

Result<MultirotorPilot> MakeAutopilot(const Multirotor& drone, MultirotorRoute route, const AutopilotLimits& limits) {
    using Out = Result<MultirotorPilot>;
    if (const auto problem = Problem(drone); !problem.empty()) {
        return Out::Failure(problem);
    }
    if (!route) {
        return Out::Failure("The flight controller needs a route");
    }
    if (!(limits.speedMs > 0.0) || !(limits.climbMs > 0.0) || !(limits.tiltDeg > 0.0) || !(limits.tiltDeg <= 60.0)) {
        return Out::Failure("The drone needs speeds larger than 0 and a tilt of up to 60 degrees");
    }
    const auto hover = EstimateHover(drone.drive, drone.massKg, drone.otherPowerW);
    if (!hover) {
        return Out::Failure(hover.error);
    }
    const double speed = hover.value.hover.turnsPerMinute * 2.0 * kPi / 60.0;
    const double motors = static_cast<double>(drone.motors.size());
    const double torque = hover.value.hover.shaftPowerW / speed / motors;
    auto mix = Mix(drone, torque * motors / hover.value.hover.thrustN);
    // In a hover every motor must pull, or the drone tips over.
    if (mix.empty() || std::any_of(mix.begin(), mix.end(), [](const auto& m) { return !(m[0] > 0.0); })) {
        return Out::Failure(
            "The motors can't steer this drone. Put the center of gravity between them, and let half of them "
            "turn the other way");
    }
    std::vector<double> thrusts;
    for (int i = 0; i <= 50; ++i) {
        const auto state = RunDrive(drone.drive, i / 50.0);
        if (!state) {
            return Out::Failure(state.error);
        }
        const double thrust = state.value.thrustN / motors;
        thrusts.push_back(thrusts.empty() ? thrust : std::max(thrust, thrusts.back()));
    }
    const double k = TorquePerAmpere(drone.drive.motor);
    const double motorSeconds =
        drone.rotorInertiaKgM2 / (k * k / drone.drive.motor.resistanceOhm + 2.0 * torque / speed);
    return Out::Success(Autopilot(drone, std::move(route), limits, std::move(mix), std::move(thrusts), motorSeconds));
}

Result<MultirotorFlight> FlyMultirotor(const Multirotor& drone, const flight::FlightStart& start, double seconds,
                                       const MultirotorPilot& pilot) {
    using Out = Result<MultirotorFlight>;
    if (const auto problem = Problem(drone); !problem.empty()) {
        return Out::Failure(problem);
    }
    if (!pilot) {
        return Out::Failure("The drone needs a pilot");
    }
    const auto hover = EstimateHover(drone.drive, drone.massKg, drone.otherPowerW);
    if (!hover) {
        return Out::Failure(hover.error);
    }
    flight::Vehicle vehicle;
    vehicle.name = "drone";
    vehicle.massKg = drone.massKg;
    vehicle.centerOfGravity = Times(drone.centerOfGravity, 1.0e-3);
    vehicle.aerodynamicCenter = vehicle.centerOfGravity;
    vehicle.inertia = drone.inertia;
    auto engine = flight::FlightEngine::Load(vehicle);
    if (!engine) {
        return Out::Failure(engine.error);
    }

    Rotors rotors(drone, hover.value.hover.turnsPerMinute);
    MultirotorFlight out;
    const auto control = [&](flight::FlightEngine& jsbsim, const FlightSample& now) {
        const double density = jsbsim.Property("atmosphere/rho-slugs_ft3").value * 515.378818;
        const Vec3 air{now.airspeed * std::cos(now.angleOfAttack) * std::cos(now.sideslip),
                       -now.airspeed * std::sin(now.sideslip),
                       -now.airspeed * std::sin(now.angleOfAttack) * std::cos(now.sideslip)};
        const auto [force, moment] = rotors.Step(pilot(now), air, now.turnRate, density, jsbsim.StepSeconds());
        jsbsim.SetOutsideForce(force, vehicle.centerOfGravity, moment);
        if (now.time >
            (static_cast<double>(out.drive.size()) - 0.5 * jsbsim.StepSeconds() / kSampleSeconds) * kSampleSeconds) {
            out.drive.push_back(rotors.Sample(now.time));
        }
        return true;
    };
    auto flown = Fly(engine.value, start, seconds, kSampleSeconds, control);
    if (!flown) {
        return Out::Failure(flown.error);
    }
    out.record = std::move(flown.value.record);
    out.problem = std::move(flown.value.problem);
    return Out::Success(std::move(out));
}

} // namespace spark3d::aircraft
