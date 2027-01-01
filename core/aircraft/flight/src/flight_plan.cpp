#include "spark3d/aircraft/flight_plan.hpp"

#include "spark3d/constants/physical_constants.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numbers>
#include <utility>

namespace spark3d::aircraft {

namespace {

using flight::FlightSample;
using kernel::Vec3;
using Out = kernel::Result<PlannedFlight>;

constexpr double kRadians = std::numbers::pi / 180.0;
constexpr double kGravity = constants::kStandardGravity;
constexpr double kClimbMs = 3.0;
constexpr double kDroneStartM = 1.0;

/// What a drone does after it has climbed to its height.
struct DroneRoute {
    FlightPlan plan;
    double speed = 1.0;
    bool climbed = false;
    double since = 0.0; // The time when it reached its height
    std::size_t corner = 0;

    MultirotorTarget operator()(const FlightSample& now) {
        const Vec3 above{0.0, 0.0, plan.heightM};
        if (!climbed) {
            climbed = std::abs(now.position.z - plan.heightM) < 0.3 && std::abs(now.velocity.z) < 0.5;
            since = now.time;
            return {above, 0.0};
        }
        const double t = now.time - since;
        const double size = plan.sizeM;
        switch (plan.maneuver) {
            case Maneuver::UpAndDown:
                return {{0.0, 0.0, t < 2.0 ? plan.heightM : kDroneStartM}, 0.0};
            case Maneuver::Square: {
                const std::array<Vec3, 4> corners{{{size, 0.0, plan.heightM},
                                                   {size, -size, plan.heightM},
                                                   {0.0, -size, plan.heightM},
                                                   {0.0, 0.0, plan.heightM}}};
                const Vec3& next = corners[std::min(corner, corners.size() - 1)];
                const double away = std::hypot(next.x - now.position.x, next.y - now.position.y);
                const double moving = std::hypot(now.velocity.x, now.velocity.y);
                if (corner < corners.size() && away < 0.5 && moving < 1.0) {
                    ++corner;
                }
                return {next, 90.0 * static_cast<double>(std::min(corner, corners.size() - 1))};
            }
            case Maneuver::Circle: {
                // It starts at the western side and turns to the right.
                const double radius = 0.5 * size;
                const double turned = std::min(speed * t / radius, 2.0 * std::numbers::pi);
                return {{radius * std::sin(turned), radius * (std::cos(turned) - 1.0), plan.heightM},
                        turned / kRadians};
            }
            default:
                return {above, 0.0};
        }
    }
};

Vec3 WindOf(const FlightPlan& plan) {
    const double from = plan.windFromDeg * kRadians;
    return {-plan.windMs * std::cos(from), plan.windMs * std::sin(from), 0.0};
}

Out FlyDrone(const Multirotor& drone, const FlightPlan& plan) {
    if (plan.heightM < kDroneStartM) {
        return Out::Failure("A drone needs to fly at least 1 m high");
    }
    DroneRoute route{.plan = plan, .speed = plan.speedMs};
    const double climbSeconds = plan.heightM / kClimbMs + 5.0;
    double seconds = climbSeconds;
    switch (plan.maneuver) {
        case Maneuver::UpAndDown:
            seconds += 2.0 + climbSeconds;
            break;
        case Maneuver::Square:
            seconds += 4.0 * (plan.sizeM / plan.speedMs + 6.0);
            break;
        case Maneuver::Circle:
            // More would need a steeper lean than the autopilot allows.
            route.speed = std::min(plan.speedMs, std::sqrt(0.35 * kGravity * 0.5 * plan.sizeM));
            seconds += std::numbers::pi * plan.sizeM / route.speed + 5.0;
            break;
        default:
            seconds += 15.0;
            break;
    }
    const auto shared = std::make_shared<DroneRoute>(route);
    AutopilotLimits limits;
    limits.speedMs = std::max(plan.speedMs, 1.0);
    limits.climbMs = kClimbMs;
    const auto pilot = MakeAutopilot(drone, [shared](const FlightSample& now) { return (*shared)(now); }, limits);
    if (!pilot) {
        return Out::Failure(pilot.error);
    }
    flight::FlightStart start;
    start.heightM = kDroneStartM;
    start.wind = WindOf(plan);
    auto flown = FlyMultirotor(drone, start, seconds, pilot.value);
    if (!flown) {
        return Out::Failure(flown.error);
    }
    return Out::Success({std::move(flown.value.record), std::move(flown.value.drive), std::move(flown.value.problem)});
}

/// Follows a circle to the right that starts at the origin, also when the wind pushes.
AirplaneTarget OnCircle(const FlightSample& now, const FlightPlan& plan) {
    const double radius = 0.5 * plan.sizeM;
    const double north = now.position.x;
    const double west = now.position.y + radius;
    const double away = std::hypot(north, west);
    // The direction from the middle, clockwise from north. The way along the circle is a right angle
    // further, and turns inwards when the airplane is outside.
    const double direction = std::atan2(-west, north);
    const double inwards = std::clamp(0.3 * (away - radius) / plan.speedMs, -0.8, 0.8);
    // The nose points into the wind so that the way over the ground is right.
    const double way = direction + 0.5 * std::numbers::pi + inwards;
    const Vec3 wind = WindOf(plan);
    const double across = wind.x * std::sin(way) + wind.y * std::cos(way); // To the left
    const double crab = std::asin(std::clamp(across / plan.speedMs, -0.9, 0.9));
    const double ground = std::hypot(now.velocity.x, now.velocity.y);
    const double bank = std::atan(ground * ground / (kGravity * radius));
    return {plan.heightM, (way + crab) / kRadians, plan.speedMs, std::min(bank / kRadians, 40.0)};
}

Out FlyPlane(const Airplane& airplane, const FlightPlan& plan) {
    auto trim = FindTrim(airplane, plan.speedMs);
    if (!trim) {
        return Out::Failure(trim.error);
    }
    double seconds = 30.0;
    Pilot pilot;
    AirplaneRoute route;
    switch (plan.maneuver) {
        case Maneuver::Circle:
            if (plan.sizeM < SmallestCircleM(plan.speedMs)) {
                return Out::Failure("The circle is too small for this speed. It must be at least " +
                                    std::to_string(static_cast<int>(std::ceil(SmallestCircleM(plan.speedMs)))) +
                                    " m across");
            }
            seconds = std::numbers::pi * plan.sizeM / plan.speedMs + 5.0;
            route = [plan](const FlightSample& now) { return OnCircle(now, plan); };
            break;
        case Maneuver::Climb:
            seconds = 6.0 * plan.sizeM / plan.speedMs + 10.0;
            route = [plan](const FlightSample& now) {
                return AirplaneTarget{plan.heightM + (now.time > 2.0 ? plan.sizeM : 0.0), 0.0, plan.speedMs, 0.0};
            };
            break;
        case Maneuver::Glide:
            trim.value.throttle = 0.0;
            seconds = 120.0;
            break;
        default:
            break;
    }
    if (route) {
        auto made = MakeAirplaneAutopilot(airplane, trim.value, plan.speedMs, std::move(route));
        if (!made) {
            return Out::Failure(made.error);
        }
        pilot = std::move(made.value);
    }
    flight::FlightStart start;
    start.heightM = plan.heightM;
    start.wind = WindOf(plan);
    start.velocity = {plan.speedMs + start.wind.x, start.wind.y, 0.0};
    start.pitchDeg = trim.value.angleOfAttackDeg;
    auto flown = FlyAirplane(airplane, start, seconds, trim.value, pilot);
    if (!flown) {
        return Out::Failure(flown.error);
    }
    PlannedFlight out{std::move(flown.value.record), {}, std::move(flown.value.problem)};
    const auto down = std::find_if(out.record.begin(), out.record.end(),
                                   [](const FlightSample& s) { return s.heightAboveGround <= 0.0; });
    if (down != out.record.end()) {
        out.record.erase(down + 1, out.record.end());
        out.problem.clear();
        if (plan.maneuver != Maneuver::Glide) {
            out.problem = "The airplane flew into the ground";
        }
    }
    return Out::Success(std::move(out));
}

} // namespace

std::vector<Maneuver> ManeuversFor(const ReadyDesign& design) {
    if (design.multirotor) {
        return {Maneuver::Hover, Maneuver::UpAndDown, Maneuver::Square, Maneuver::Circle};
    }
    return {Maneuver::Straight, Maneuver::Circle, Maneuver::Climb, Maneuver::Glide};
}

double SmallestCircleM(double speedMs) { return 2.0 * speedMs * speedMs / (kGravity * std::tan(35.0 * kRadians)); }

kernel::Result<PlannedFlight> FlyPlan(const ReadyDesign& design, const FlightPlan& plan) {
    const auto usable = ManeuversFor(design);
    if (std::find(usable.begin(), usable.end(), plan.maneuver) == usable.end()) {
        return Out::Failure("This aircraft can't fly this maneuver");
    }
    if (!(plan.heightM > 0.0) || !(plan.sizeM > 0.0) || !(plan.speedMs > 0.0) || !(plan.windMs >= 0.0) ||
        !std::isfinite(plan.heightM + plan.sizeM + plan.speedMs + plan.windMs + plan.windFromDeg)) {
        return Out::Failure("The flight needs a height, a size and a speed above 0");
    }
    if (design.multirotor) {
        return FlyDrone(*design.multirotor, plan);
    }
    if (!design.airplane) {
        return Out::Failure("The design has no data for a flight");
    }
    if (plan.windMs > 0.6 * plan.speedMs) {
        return Out::Failure("The wind is too strong for this speed");
    }
    return FlyPlane(design.airplane->airplane, plan);
}

} // namespace spark3d::aircraft
