#pragma once

#include <array>
#include <optional>
#include <string_view>

namespace spark3d::aircraft {

enum class BatteryType { LiPo,
                         LiIon,
                         LiFe,
                         NiMH };

/// What is usual for a type of battery. The label of a pack or a test of it knows better.
struct BatteryChemistry {
    BatteryType type = BatteryType::LiPo;
    std::string_view name;      // As it is written in files and shown
    double cellVoltage = 0.0;   // Average while it empties
    double usablePart = 0.0;    // Emptying it further harms it, or gives hardly any power
    double wattHoursPerKg = 0.0; // Of a pack with its wires
    double ohmMah = 0.0;        // Resistance of one cell times its capacity
};

[[nodiscard]] const std::array<BatteryChemistry, 4>& BatteryChemistries();
[[nodiscard]] const BatteryChemistry& ChemistryOf(BatteryType type);
[[nodiscard]] std::optional<BatteryType> BatteryTypeNamed(std::string_view name);

} // namespace spark3d::aircraft
