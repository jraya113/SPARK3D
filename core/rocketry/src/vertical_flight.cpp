#include "spark3d/rocketry/vertical_flight.hpp"

#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/mass_properties.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::rocketry {

VerticalFlight EstimateVerticalFlight(const RocketDesign& design,
                                      const Motor& motor,
                                      const LaunchConditions& conditions) {
    constexpr double kStep = 0.002;
    constexpr double kMaxTime = 600.0;
    const RocketAerodynamics aerodynamics(design);
    const MassProperties empty = EmptyMass(design);

    VerticalFlight flight;
    flight.burnTime = motor.BurnTime();
    MassProperties loaded = empty;
    loaded.Add(CylinderMass(motor.totalMass, design.motorAftPosition - motor.length, motor.length,
                            motor.diameter / 2.0));
    flight.marginAtLaunch = StabilityMargin(aerodynamics, loaded.centerOfGravity);

    const auto acceleration = [&](double time, double height, double speed) {
        const double altitude = conditions.siteHeight + height;
        const Air air = StandardAir(altitude, conditions.temperature, conditions.pressure);
        const double drag = 0.5 * air.density * speed * std::abs(speed) * aerodynamics.ReferenceArea()
                            * aerodynamics.Drag(speed, air).Total();
        const double gravity = 9.80665 * std::pow(6371000.0 / (6371000.0 + altitude), 2);
        return (motor.Thrust(time) - drag) / (empty.mass + motor.Mass(time)) - gravity;
    };

    double time = 0.0;
    double height = 0.0;
    double speed = 0.0;
    while (time < kMaxTime) {
        if (!flight.liftsOff) {
            // The pad holds the rocket up until the thrust is more than its weight.
            if (acceleration(time, 0.0, 0.0) <= 0.0) {
                time += kStep;
                if (time > flight.burnTime) {
                    return flight;
                }
                continue;
            }
            flight.liftsOff = true;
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
            const double share = speed / (speed - newSpeed);
            flight.timeToApogee = time + share * kStep;
            flight.apogee = std::max(height + 0.5 * speed * share * kStep, flight.apogee);
            // A weak start can stall while the motor is still building up.
            if (time > flight.burnTime) {
                return flight;
            }
            height = std::max(newHeight, 0.0);
            speed = height > 0.0 ? newSpeed : 0.0;
            time += kStep;
            continue;
        }
        time += kStep;
        height = newHeight;
        speed = newSpeed;
        if (speed > flight.maxSpeed) {
            flight.maxSpeed = speed;
            flight.maxMach = speed
                             / StandardAir(conditions.siteHeight + height, conditions.temperature,
                                           conditions.pressure).soundSpeed;
        }
    }
    return flight;
}

} // namespace spark3d::rocketry
