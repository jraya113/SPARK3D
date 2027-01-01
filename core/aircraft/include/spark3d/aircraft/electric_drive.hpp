#pragma once

#include "spark3d/aircraft/battery_types.hpp"
#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::aircraft {

/// How a propeller behaves at one advance ratio, which is speed / (turns per second * diameter).
struct PropellerPoint {
    double advanceRatio = 0.0;
    double thrustCoefficient = 0.0; // Thrust / (air density * turns per second^2 * diameter^4)
    double powerCoefficient = 0.0;  // Power / (air density * turns per second^3 * diameter^5)
};

struct Propeller {
    double diameterMm = 240.0;
    std::vector<PropellerPoint> points; // With growing advance ratios, the first at 0
    double pitchMm = 0.0;               // How far it would move in a turn without slip. 0 when nobody knows
    int blades = 0;                     // 0 when nobody knows
};

/// A brushless motor, as its maker describes it.
struct Motor {
    double turnsPerVolt = 960.0; // "Kv", in turns per minute
    double resistanceOhm = 0.1;
    double noLoadCurrentA = 0.5;
    double maxCurrentA = 20.0;
};

struct Battery {
    int cells = 4;
    double cellVoltage = 3.7; // Average while it empties
    double capacityMah = 5000.0;
    double resistanceOhm = 0.02; // Of the whole pack
    double usablePart = 0.8;     // Emptying it further harms it
    BatteryType type = BatteryType::LiPo;
};

/// Motors that share one battery and all run alike.
struct ElectricDrive {
    int motorCount = 4;
    Motor motor;
    Propeller propeller;
    Battery battery;
};

struct DriveState {
    double throttle = 0.0; // 0 to 1
    double turnsPerMinute = 0.0;
    double thrustN = 0.0;       // Of all motors together
    double motorCurrentA = 0.0; // Of one motor
    double batteryCurrentA = 0.0;
    double batteryVoltage = 0.0; // Under this load
    double shaftPowerW = 0.0;    // Of all motors together
    bool motorOverloaded = false;
};

/// Between the test values of the propeller. Outside of them the nearest one is kept.
[[nodiscard]] PropellerPoint PropellerAt(const Propeller& propeller, double advanceRatio);

/// What the drive does at a throttle and a speed through the air along the propeller shaft. Other
/// devices on the battery draw `otherPowerW`.
[[nodiscard]] kernel::Result<DriveState> RunDrive(const ElectricDrive& drive, double throttle, double speedMps = 0.0,
                                                  double airDensity = constants::kSeaLevelAirDensity, double otherPowerW = 0.0);

struct HoverEstimate {
    DriveState hover;
    DriveState fullThrottle;
    double minutes = 0.0;        // Until the usable part of the battery is empty
    double thrustToWeight = 0.0; // At full throttle. 2 or more flies well
};

/// Fails when the drive can't lift the mass. Other devices on the battery draw `otherPowerW`.
[[nodiscard]] kernel::Result<HoverEstimate> EstimateHover(const ElectricDrive& drive, double massKg,
                                                          double otherPowerW = 0.0, double airDensity = constants::kSeaLevelAirDensity);

} // namespace spark3d::aircraft
