#pragma once

#include "spark3d/aircraft/electric_drive.hpp"

#include <nlohmann/json_fwd.hpp>

// The motor, the propeller and the battery in a design.json.
namespace spark3d::aircraft {

/// Throws when something is missing.
[[nodiscard]] ElectricDrive ReadDrive(const nlohmann::json& in, int motors);

[[nodiscard]] nlohmann::json MotorJson(const Motor& motor);
[[nodiscard]] nlohmann::json PropellerJson(const Propeller& propeller);
[[nodiscard]] nlohmann::json BatteryJson(const Battery& battery);
[[nodiscard]] nlohmann::json DriveJson(const Motor& motor, const Propeller& propeller, const Battery& battery);

} // namespace spark3d::aircraft
