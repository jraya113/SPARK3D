#include "spark3d/rocketry/vertical_flight.hpp"

#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/mass_properties.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::rocketry {

namespace {

/// Keeps the largest values of the flight
void KeepRecords(const StagedRocket& rocket, double& time, double kStep, double& height, double newHeight, double& speed,
                 double newSpeed, const LaunchConditions& conditions, VerticalFlight& flight) {
    const int last = rocket.LastStage(time);
    const double before = time;
    time += kStep;
    height = newHeight;
    speed = newSpeed;
    const Air air = StandardAir(conditions.siteHeight + height, conditions.temperature, conditions.pressure);
    double& pressure = flight.highestPressures[rocket.PhaseAt(before)];
    pressure = std::max(pressure, 0.5 * air.density * speed * speed);
    for (int i = last; i > rocket.LastStage(time); --i) {
        flight.stages[static_cast<std::size_t>(i)].dropHeight = height;
    }
    for (int i = 0; i < rocket.SideCount(); ++i) {
        if (rocket.HasSide(i, before) && !rocket.HasSide(i, time)) {
            flight.sides[static_cast<std::size_t>(i)].dropHeight = height;
        }
    }
    if (speed > flight.maxSpeed) {
        flight.maxSpeed = speed;
        flight.maxMach = speed / air.soundSpeed;
    }
}

} // namespace

VerticalFlight EstimateVerticalFlight(const RocketDesign& design,
                                      const MotorPlan& motors,
                                      const LaunchConditions& conditions) {
    constexpr double kStep = 0.002;
    constexpr double kMaxTime = 600.0;
    constexpr int kStepsPerMoment = 5;
    const StagedRocket rocket(design, motors);

    VerticalFlight flight;
    flight.burnTime = rocket.Times(0).burnout;
    const double firstBurnout = rocket.FirstBurnout();
    flight.highestPressures.resize(rocket.Phases().size());
    flight.marginAtLaunch = rocket.Margin(rocket.StageCount() - 1);
    for (int i = 0; i < rocket.StageCount(); ++i) {
        flight.stages.push_back({rocket.Times(i), 0.0, rocket.Margin(i)});
    }
    for (int i = 0; i < rocket.SideCount(); ++i) {
        const StageTimes& times = rocket.SideTimes(i);
        flight.sides.push_back({times, 0.0, std::isfinite(times.drop) ? rocket.PhaseMargin(rocket.PhaseAt(times.drop)) : 0.0});
    }

    const auto acceleration = [&](double time, double height, double speed) {
        const double altitude = conditions.siteHeight + height;
        const Air air = StandardAir(altitude, conditions.temperature, conditions.pressure);
        const RocketAerodynamics& aerodynamics = rocket.Aerodynamics(time);
        const double drag = 0.5 * air.density * speed * std::abs(speed) * aerodynamics.ReferenceArea()
                            * aerodynamics.Drag(speed, air).Total();
        const double gravity = constants::kStandardGravity * std::pow(constants::kEarthRadius / (constants::kEarthRadius + altitude), 2);
        return (rocket.Thrust(time) - drag) / rocket.Mass(time) - gravity;
    };

    double time = 0.0;
    double height = 0.0;
    double speed = 0.0;
    int steps = 0;
    while (time < kMaxTime) {
        if (!flight.liftsOff) {
            // The pad holds the rocket up until the thrust is more than its weight.
            if (acceleration(time, 0.0, 0.0) <= 0.0) {
                time += kStep;
                if (time > firstBurnout) {
                    return flight;
                }
                continue;
            }
            flight.liftsOff = true;
        }
        if (steps++ % kStepsPerMoment == 0) {
            flight.moments.push_back({time, height, speed});
        }
        const double a1 = acceleration(time, height, speed);
        const double v2 = speed + a1 * kStep / 2.0;
        const double a2 = acceleration(time + kStep / 2.0, height + speed * kStep / 2.0, v2);
        const double v3 = speed + a2 * kStep / 2.0;
        const double a3 = acceleration(time + kStep / 2.0, height + v2 * kStep / 2.0, v3);
        const double v4 = speed + a3 * kStep;
        const double a4 = acceleration(time + kStep, height + v3 * kStep, v4);
        const double newHeight = height + kStep / 6.0 * (speed + 2.0 * v2 + 2.0 * v3 + v4);
        const double newSpeed = speed + kStep / 6.0 * (a1 + 2.0 * a2 + 2.0 * a3 + a4);
        flight.maxAcceleration = std::max(flight.maxAcceleration, a1);
        if (height < conditions.railLength && newHeight >= conditions.railLength) {
            const double share = (conditions.railLength - height) / (newHeight - height);
            flight.railExitSpeed = speed + share * (newSpeed - speed);
        }
        if (newSpeed <= 0.0) {
            if (speed > 0.0) {
                const double share = speed / (speed - newSpeed);
                const double top = height + 0.5 * speed * share * kStep;
                if (top > flight.apogee) {
                    flight.apogee = top;
                    flight.timeToApogee = time + share * kStep;
                }
            }
            if (time > rocket.LastBurnout()) {
                return flight;
            }
            if (time > firstBurnout && rocket.Thrust(time) <= 0.0) {
                flight.turnsTooEarly = true;
                return flight;
            }
            // A weak start can stall while the motor is still building up.
            height = std::max(newHeight, 0.0);
            speed = height > 0.0 ? newSpeed : 0.0;
            time += kStep;
            continue;
        }
        KeepRecords(rocket, time, kStep, height, newHeight, speed, newSpeed, conditions, flight);
    }
    return flight;
}

} // namespace spark3d::rocketry
