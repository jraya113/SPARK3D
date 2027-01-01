#include "spark3d/rocketry/landing_spread.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>
#include <utility>

namespace spark3d::rocketry {

namespace {

constexpr double kDegrees = std::numbers::pi / 180.0;
constexpr double kFarthest = 3.0;
constexpr double kLargestTilt = 79.0; // FlyRocket takes less than 80.

/// Normally distributed numbers. The standard library's own differ between compilers.
class Deviations {
public:
    explicit Deviations(std::uint32_t seed) : random_(seed) {}

    double Next() {
        const double size = std::sqrt(-2.0 * std::log(1.0 - Uniform()));
        return std::clamp(size * std::cos(2.0 * std::numbers::pi * Uniform()), -kFarthest, kFarthest);
    }
    /// A factor around 1 that stays positive.
    double Factor(double share) { return std::max(0.05, 1.0 + share * Next()); }

private:
    double Uniform() { return random_() / 4294967296.0; } // From 0 to below 1

    std::mt19937 random_;
};

void Strengthen(Motor& motor, double factor) {
    for (auto& point : motor.curve) {
        point.thrust *= factor;
    }
}

void MakeHeavier(RocketDesign& design, double factor) {
    for (auto& section : design.body) {
        section.density *= factor;
    }
    for (auto& fins : design.fins) {
        fins.density *= factor;
    }
    for (auto& lug : design.lugs) {
        lug.density *= factor;
    }
    for (auto& button : design.buttons) {
        button.density *= factor;
    }
    for (auto& item : design.masses) {
        item.mass *= factor;
    }
    for (auto& side : design.sides) {
        MakeHeavier(side.design, factor);
    }
}

} // namespace

double LandingPoint::Distance() const {
    return std::hypot(north, east);
}

double LandingSpread::DistanceOf(double share) const {
    if (points.empty()) {
        return 0.0;
    }
    std::vector<double> distances;
    for (const auto& point : points) {
        distances.push_back(point.Distance());
    }
    std::ranges::sort(distances);
    const double count = static_cast<double>(distances.size());
    const double place = std::ceil(std::clamp(share, 0.0, 1.0) * count - 1.0e-9);
    return distances[static_cast<std::size_t>(std::max(1.0, place)) - 1];
}

double LandingSpread::LowestApogee() const {
    return points.empty() ? 0.0 : std::ranges::min(points, {}, &LandingPoint::apogee).apogee;
}

double LandingSpread::HighestApogee() const {
    return points.empty() ? 0.0 : std::ranges::max(points, {}, &LandingPoint::apogee).apogee;
}

kernel::Result<LandingSpread> SpreadLandings(const RocketDesign& design, const MotorPlan& motors, const RocketLaunch& launch,
                                             const LaunchSpread& spread, int launches, std::uint32_t seed,
                                             const std::function<void(int)>& onLaunch, const std::atomic<bool>* cancel) {
    using Out = kernel::Result<LandingSpread>;
    if (launches < 1) {
        return Out::Failure("The landing map needs at least one launch");
    }
    for (const double value : {spread.windSpeed, spread.windFrom, spread.railTilt, spread.motorImpulse, spread.weight,
                               spread.drag, spread.parachuteDrag, spread.ejectionDelay}) {
        if (!(value >= 0.0) || !std::isfinite(value)) {
            return Out::Failure("The differences between the launches can't be below zero");
        }
    }
    Deviations deviations(seed);
    LandingSpread result;
    std::string lastError;
    for (int i = 0; i < launches; ++i) {
        if (cancel && *cancel) {
            return Out::Failure("");
        }
        RocketLaunch varied = launch;
        varied.windSpeed = std::max(0.0, launch.windSpeed + spread.windSpeed * deviations.Next());
        varied.windFrom = launch.windFrom + spread.windFrom * deviations.Next();
        const double tiltNorth = launch.railTilt * std::cos(launch.railDirection * kDegrees) + spread.railTilt * deviations.Next();
        const double tiltEast = launch.railTilt * std::sin(launch.railDirection * kDegrees) + spread.railTilt * deviations.Next();
        varied.railTilt = std::min(kLargestTilt, std::hypot(tiltNorth, tiltEast));
        varied.railDirection = std::atan2(tiltEast, tiltNorth) / kDegrees;
        varied.dragFactor = launch.dragFactor * deviations.Factor(spread.drag);
        const double canopy = deviations.Factor(spread.parachuteDrag); // Of all of them alike
        for (auto& parachute : varied.parachutes) {
            parachute.dragArea *= canopy;
        }
        const double delay = deviations.Factor(spread.ejectionDelay);
        if (varied.ejectionDelay) {
            *varied.ejectionDelay *= delay;
        }
        RocketDesign heavier = design;
        MakeHeavier(heavier, deviations.Factor(spread.weight));
        MotorPlan stronger = motors;
        Strengthen(stronger.top, deviations.Factor(spread.motorImpulse));
        for (auto& booster : stronger.boosters) {
            Strengthen(booster.motor, deviations.Factor(spread.motorImpulse));
        }
        for (auto& side : stronger.sides) { // All of a group alike, because the flight has no force from one side
            if (side.motor) {
                Strengthen(*side.motor, deviations.Factor(spread.motorImpulse));
            }
        }

        const auto flight = FlyRocket(heavier, stronger, varied);
        if (flight && flight.value.landingTime) {
            const auto& f = flight.value;
            result.points.push_back({f.landingNorth, f.landingEast, f.apogee, f.landingSpeed, f.HaveAllOpened()});
        } else {
            ++result.failed;
            lastError = flight ? flight.value.problem : flight.error;
        }
        if (onLaunch) {
            onLaunch(i + 1);
        }
    }
    if (result.points.empty()) {
        return Out::Failure(lastError.empty() ? "The rocket does not leave the pad" : lastError);
    }
    return Out::Success(std::move(result));
}

} // namespace spark3d::rocketry
