#include "spark3d/aircraft/performance.hpp"

#include "spark3d/constants/physical_constants.hpp"

#include "aero_table.hpp"

#include <string>
#include <utility>

namespace spark3d::aircraft {

namespace {

constexpr double kGravity = constants::kStandardGravity;
constexpr double kStepMs = 0.5;
constexpr double kFastestMs = 80.0;

} // namespace

kernel::Result<AirplanePerformance> MeasurePerformance(const Airplane& airplane) {
    using Out = kernel::Result<AirplanePerformance>;
    AirplanePerformance out;
    std::string problem;
    const Battery& battery = airplane.drive.battery;
    for (double speed = 2.0; speed <= kFastestMs; speed += kStepMs) {
        const auto trim = FindTrim(airplane, speed);
        if (!trim) {
            if (!out.speeds.empty()) {
                break;
            }
            problem = trim.error;
            continue;
        }
        SpeedPoint point{speed, trim.value, 0.0, 0.0, 0.0};
        const double current = trim.value.drive.batteryCurrentA;
        point.powerW = current * trim.value.drive.batteryVoltage;
        point.minutes = current > 0.0 ? battery.capacityMah * battery.usablePart * 0.06 / current : 0.0;
        point.liftToDrag = airplane.massKg * kGravity / trim.value.thrustN;
        out.speeds.push_back(std::move(point));
    }
    if (out.speeds.empty()) {
        return Out::Failure(problem);
    }
    const double neutral = At(airplane.air.points, out.speeds[out.speeds.size() / 2].trim.angleOfAttackDeg,
                              [](const AeroPoint& p) { return p.neutralPointMm; });
    out.staticMargin = (neutral - airplane.centerOfGravity.x) / airplane.air.chordMm;
    out.wingLoadKgM2 = airplane.massKg / (airplane.air.areaMm2 * 1.0e-6);
    return Out::Success(std::move(out));
}

std::vector<LoadPoint> MeasureLoads(const Multirotor& drone) {
    std::vector<LoadPoint> out;
    const double step = 0.05 * drone.massKg;
    for (int i = 0; i <= 400; ++i) {
        const double extra = i * step;
        const auto hover = EstimateHover(drone.drive, drone.massKg + extra, drone.otherPowerW);
        if (!hover || hover.value.thrustToWeight < 1.5 || hover.value.hover.motorOverloaded) {
            break;
        }
        out.push_back({extra, hover.value});
    }
    return out;
}

} // namespace spark3d::aircraft
