#include "aero_table.hpp"
#include "spark3d/aircraft/attitude.hpp"
#include "spark3d/aircraft/airplane_flight.hpp"
#include "spark3d/constants/physical_constants.hpp"

#include <memory>
#include <numbers>
#include <utility>

namespace spark3d::aircraft {

namespace {

using flight::FlightSample;

constexpr double kRadians = std::numbers::pi / 180.0;
constexpr double kGravity = constants::kStandardGravity;
constexpr double kDensity = constants::kSeaLevelAirDensity;
constexpr double kMostBank = 45.0 * kRadians;
constexpr double kMostSurfaceDeg = 22.0;
constexpr double kMostClimb = 0.2;   // As the slope of the path
constexpr double kRollSpeed = 4.0;   // How quickly the bank is corrected, in radians per second
constexpr double kCourseSpeed = 1.0; // The same for the heading
constexpr double kPitchSpeed = 5.0;  // The same for the pitch
constexpr double kDamping = 0.8;

struct State {
    Airplane airplane;
    Trim trim;
    double trimSpeed = 0.0;
    AirplaneRoute route;
    std::size_t ailerons = 0;
    double lastTime = 0.0;
    double heightSum = 0.0; // Slope that keeps the height, learned during the flight
    double speedSum = 0.0;  // The same for the throttle

    AirplaneControls Fly(const FlightSample& now) {
        const double step = std::clamp(now.time - lastTime, 0.0, 0.1);
        lastTime = now.time;
        const AirplaneTarget target = route(now);
        const Attitude is = AttitudeOf(now);
        const auto& points = airplane.air.points;
        const double speed = std::max(now.airspeed, 0.5 * trimSpeed);
        const double angleDeg = now.angleOfAttack / kRadians;
        const double force = 0.5 * kDensity * speed * speed * airplane.air.areaMm2 * 1.0e-6;
        const double span = airplane.air.spanMm * 1.0e-3;
        const double chord = airplane.air.chordMm * 1.0e-3;
        const auto at = [&](double degrees, auto get) { return At(points, degrees, get); };

        AirplaneControls out;
        out.surfacesDeg.assign(points[0].controls.size(), 0.0);

        const double course = Shortest(target.headingDeg * kRadians - is.heading);
        const double bank =
            std::clamp(target.bankDeg * kRadians + kCourseSpeed * speed / kGravity * course, -kMostBank, kMostBank);
        const double rollRate = now.turnRate.x;
        const double rollWanted =
            kRollSpeed * kRollSpeed * Shortest(bank - is.bank) - 2.0 * kDamping * kRollSpeed * rollRate;
        const double rollByAilerons = at(angleDeg, [&](const AeroPoint& p) { return p.controls[ailerons].roll; });
        const double rollNow =
            at(angleDeg, [](const AeroPoint& p) { return p.rollByRollRate; }) * rollRate * span / (2.0 * speed);
        const double aileron = (rollWanted * airplane.inertia.xx / (force * span) - rollNow) / rollByAilerons;
        out.surfacesDeg[ailerons] = std::clamp(aileron / kRadians, -kMostSurfaceDeg, kMostSurfaceDeg);

        // A turn needs more lift, and so does a slower flight.
        const double load = 1.0 / std::cos(std::clamp(is.bank, -1.1, 1.1));
        const double trimAngle = trim.angleOfAttackDeg;
        const double trimLift = at(trimAngle, [](const AeroPoint& p) { return p.lift; });
        const double slope = std::max(1.0, at(trimAngle, [](const AeroPoint& p) { return p.liftByAngle; }));
        const double liftWanted = trimLift * load * trimSpeed * trimSpeed / (speed * speed);
        const double angle =
            std::min(trimAngle * kRadians + (liftWanted - trimLift) / slope, points.back().angleDeg * kRadians);
        const double below = target.heightM - now.heightAboveGround;
        if (std::abs(below) < 3.0) {
            heightSum = std::clamp(heightSum + 0.01 * below * step, -0.1, 0.1);
        }
        const double sinking = now.velocity.z / speed;
        const double climb = std::clamp(0.8 * below / speed, -kMostClimb, kMostClimb);
        const double pitch = angle + climb + heightSum + 0.5 * (climb - sinking);
        const double pitchRate = -now.turnRate.y;
        // In a turn the nose keeps coming up to follow the circle.
        const double turning = kGravity / speed * std::sin(is.bank) * std::tan(std::clamp(is.bank, -1.1, 1.1));
        const double pitchWanted =
            kPitchSpeed * kPitchSpeed * (pitch - is.pitch) - 2.0 * kDamping * kPitchSpeed * (pitchRate - turning);
        const std::size_t elevator = airplane.pitchControl;
        const double pitchByElevator = at(angleDeg, [&](const AeroPoint& p) { return p.controls[elevator].pitch; });
        const double pitchNow =
            at(angleDeg, [](const AeroPoint& p) { return p.pitch; }) -
            at(trimAngle, [](const AeroPoint& p) { return p.pitch; }) +
            at(angleDeg, [](const AeroPoint& p) { return p.pitchByPitchRate; }) * pitchRate * chord / (2.0 * speed);
        const double turned = (pitchWanted * airplane.inertia.yy / (force * chord) - pitchNow) / pitchByElevator;
        out.surfacesDeg[elevator] = std::clamp(trim.elevatorDeg + turned / kRadians, -kMostSurfaceDeg, kMostSurfaceDeg);

        const double slow = target.speedMs - now.airspeed;
        speedSum = std::clamp(speedSum + 0.03 * slow * step, -0.3, 0.3);
        // Climbing takes thrust in proportion to the weight.
        const double byWeight = airplane.massKg * kGravity * climb / std::max(trim.thrustN, 0.01) * 0.5;
        out.throttle = std::clamp(trim.throttle * (1.0 + byWeight) + 0.15 * slow + speedSum, 0.0, 1.0);
        return out;
    }
};

} // namespace

kernel::Result<Pilot> MakeAirplaneAutopilot(const Airplane& airplane, const Trim& trim, double trimSpeedMs,
                                            AirplaneRoute route) {
    using Out = kernel::Result<Pilot>;
    if (airplane.air.points.empty() || airplane.pitchControl >= airplane.air.points[0].controls.size()) {
        return Out::Failure("The airplane needs its airflow and an elevator");
    }
    if (!route || !(trimSpeedMs > 0.0)) {
        return Out::Failure("The autopilot needs a route and a speed");
    }
    auto state = std::make_shared<State>();
    const auto& controls = airplane.air.points[0].controls;
    const auto strongest = std::max_element(controls.begin(), controls.end(), [](const auto& a, const auto& b) {
        return std::abs(a.roll) < std::abs(b.roll);
    });
    state->ailerons = static_cast<std::size_t>(strongest - controls.begin());
    if (std::abs(strongest->roll) < 0.02 || state->ailerons == airplane.pitchControl) {
        return Out::Failure("The autopilot can only steer an airplane with ailerons");
    }
    state->airplane = airplane;
    state->trim = trim;
    state->trimSpeed = trimSpeedMs;
    state->route = std::move(route);
    return Out::Success([state](const FlightSample& now) { return state->Fly(now); });
}

} // namespace spark3d::aircraft
