#include "spark3d/aircraft/electric_drive.hpp"

#include "spark3d/constants/physical_constants.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

namespace spark3d::aircraft {

namespace {

constexpr double kGravity = constants::kStandardGravity;

std::string Problem(const ElectricDrive& d, double airDensity) {
    if (d.motorCount < 1) {
        return "The drive needs a motor";
    }
    if (!(d.motor.turnsPerVolt > 0.0) || !(d.motor.resistanceOhm > 0.0) || !(d.motor.noLoadCurrentA >= 0.0) ||
        !(d.motor.maxCurrentA > 0.0)) {
        return "The motor needs its turns per volt, resistance, no-load current and highest current";
    }
    if (d.battery.cells < 1 || !(d.battery.cellVoltage > 0.0) || !(d.battery.capacityMah > 0.0) ||
        !(d.battery.resistanceOhm >= 0.0) || !(d.battery.usablePart > 0.0) || d.battery.usablePart > 1.0) {
        return "The battery needs cells, a voltage, a capacity and a usable part of up to 1";
    }
    if (!(d.propeller.diameterMm > 0.0) || d.propeller.points.empty() ||
        d.propeller.points.front().advanceRatio != 0.0) {
        return "The propeller needs a diameter, and test values that start at an advance ratio of 0";
    }
    for (std::size_t i = 0; i < d.propeller.points.size(); ++i) {
        const auto& p = d.propeller.points[i];
        if (!std::isfinite(p.thrustCoefficient) || !std::isfinite(p.powerCoefficient) ||
            (i > 0 && !(p.advanceRatio > d.propeller.points[i - 1].advanceRatio))) {
            return "The test values of the propeller must have growing advance ratios";
        }
    }
    if (!(d.propeller.points.front().thrustCoefficient > 0.0) || !(d.propeller.points.front().powerCoefficient > 0.0)) {
        return "The propeller must give thrust and take power when it stands still in the air";
    }
    if (!(airDensity > 0.0)) {
        return "The air needs a density";
    }
    return {};
}

/// `otherPowerW` of other devices lowers the battery voltage too.
DriveState Settle(const ElectricDrive& drive, double throttle, double speed, double density, double otherPowerW) {
    const Motor& motor = drive.motor;
    const double restVoltage = drive.battery.cells * drive.battery.cellVoltage;
    const double turnsPerVolt = motor.turnsPerVolt / 60.0; // Per second
    const double diameter = drive.propeller.diameterMm / 1000.0;
    // Newton metres per ampere
    const double torquePerAmpere = 1.0 / (2.0 * std::numbers::pi * turnsPerVolt);
    const double otherCurrent = otherPowerW / restVoltage;

    // The controller switches the battery on and off, so the battery gives the motor current only
    // for the `throttle` part of the time. Its voltage sinks by its resistance.
    const auto currentAt = [&](double turns) {
        const double drop = drive.battery.resistanceOhm;
        return (throttle * (restVoltage - otherCurrent * drop) - turns / turnsPerVolt) /
               (motor.resistanceOhm + throttle * throttle * drive.motorCount * drop);
    };
    const auto coefficientsAt = [&](double turns) {
        return PropellerAt(drive.propeller, turns > 0.0 ? speed / (turns * diameter) : 0.0);
    };
    // Torque left over. It falls as the turns grow.
    const auto excess = [&](double turns) {
        const double needed = coefficientsAt(turns).powerCoefficient * density * turns * turns * std::pow(diameter, 5) /
                              (2.0 * std::numbers::pi);
        return (currentAt(turns) - motor.noLoadCurrentA) * torquePerAmpere - needed;
    };

    DriveState state;
    state.throttle = throttle;
    state.batteryCurrentA = otherCurrent;
    double turns = 0.0;
    if (excess(0.0) > 0.0) {
        double low = 0.0;
        double high = throttle * restVoltage * turnsPerVolt * 4.0; // A windmilling propeller can turn faster
        for (int i = 0; i < 100; ++i) {
            turns = 0.5 * (low + high);
            (excess(turns) > 0.0 ? low : high) = turns;
        }
        const PropellerPoint propeller = coefficientsAt(turns);
        state.turnsPerMinute = 60.0 * turns;
        state.motorCurrentA = currentAt(turns);
        state.thrustN =
            drive.motorCount * propeller.thrustCoefficient * density * turns * turns * std::pow(diameter, 4);
        state.shaftPowerW =
            drive.motorCount * propeller.powerCoefficient * density * std::pow(turns, 3) * std::pow(diameter, 5);
        state.batteryCurrentA += throttle * drive.motorCount * state.motorCurrentA;
    }
    state.batteryVoltage = restVoltage - state.batteryCurrentA * drive.battery.resistanceOhm;
    state.motorOverloaded = state.motorCurrentA > motor.maxCurrentA;
    return state;
}

} // namespace

PropellerPoint PropellerAt(const Propeller& propeller, double advanceRatio) {
    const auto& points = propeller.points;
    const auto next = std::upper_bound(points.begin(), points.end(), advanceRatio,
                                       [](double ratio, const PropellerPoint& p) { return ratio < p.advanceRatio; });
    if (next == points.begin()) {
        return points.front();
    }
    if (next == points.end()) {
        return points.back();
    }
    const auto& a = *(next - 1);
    const double part = (advanceRatio - a.advanceRatio) / (next->advanceRatio - a.advanceRatio);
    return {advanceRatio, std::lerp(a.thrustCoefficient, next->thrustCoefficient, part),
            std::lerp(a.powerCoefficient, next->powerCoefficient, part)};
}

kernel::Result<DriveState> RunDrive(const ElectricDrive& drive, double throttle, double speedMps, double airDensity,
                                    double otherPowerW) {
    using Out = kernel::Result<DriveState>;
    if (const auto problem = Problem(drive, airDensity); !problem.empty()) {
        return Out::Failure(problem);
    }
    if (!(throttle >= 0.0 && throttle <= 1.0)) {
        return Out::Failure("The throttle goes from 0 to 1");
    }
    if (!(speedMps >= 0.0) || !std::isfinite(speedMps)) {
        return Out::Failure("The speed can't be negative");
    }
    if (!(otherPowerW >= 0.0) || !std::isfinite(otherPowerW)) {
        return Out::Failure("The power of other devices can't be negative");
    }
    return Out::Success(Settle(drive, throttle, speedMps, airDensity, otherPowerW));
}

kernel::Result<HoverEstimate> EstimateHover(const ElectricDrive& drive, double massKg, double otherPowerW,
                                            double airDensity) {
    using Out = kernel::Result<HoverEstimate>;
    if (const auto problem = Problem(drive, airDensity); !problem.empty()) {
        return Out::Failure(problem);
    }
    if (!(massKg > 0.0) || !std::isfinite(massKg) || !(otherPowerW >= 0.0) || !std::isfinite(otherPowerW)) {
        return Out::Failure("The mass must be larger than 0, and the power of other devices not negative");
    }
    const double weight = massKg * kGravity;
    HoverEstimate estimate;
    estimate.fullThrottle = Settle(drive, 1.0, 0.0, airDensity, otherPowerW);
    estimate.thrustToWeight = estimate.fullThrottle.thrustN / weight;
    if (estimate.thrustToWeight < 1.0) {
        return Out::Failure("The motors can lift " +
                            std::to_string(static_cast<int>(estimate.fullThrottle.thrustN / kGravity * 1000.0)) +
                            " g, which is less than the aircraft weighs");
    }
    double low = 0.0;
    double high = 1.0;
    for (int i = 0; i < 60; ++i) {
        const double throttle = 0.5 * (low + high);
        (Settle(drive, throttle, 0.0, airDensity, otherPowerW).thrustN < weight ? low : high) = throttle;
    }
    estimate.hover = Settle(drive, high, 0.0, airDensity, otherPowerW);
    estimate.minutes =
        60.0 * drive.battery.capacityMah / 1000.0 * drive.battery.usablePart / estimate.hover.batteryCurrentA;
    return Out::Success(estimate);
}

} // namespace spark3d::aircraft
