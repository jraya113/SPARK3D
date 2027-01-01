#include "spark3d/aircraft/battery_types.hpp"

#include <algorithm>
#include <cstddef>

namespace spark3d::aircraft {

const std::array<BatteryChemistry, 4>& BatteryChemistries() {
    // Typical values of packs for models. Li-ion is meant for packs of round 18650 and 21700 cells,
    // which hold more but give less current.
    static constexpr std::array<BatteryChemistry, 4> kAll{{{BatteryType::LiPo, "LiPo", 3.7, 0.8, 135.0, 10.0},
                                                           {BatteryType::LiIon, "Li-ion", 3.6, 0.9, 210.0, 75.0},
                                                           {BatteryType::LiFe, "LiFe", 3.2, 0.9, 90.0, 20.0},
                                                           {BatteryType::NiMH, "NiMH", 1.2, 0.9, 60.0, 15.0}}};
    return kAll;
}

const BatteryChemistry& ChemistryOf(BatteryType type) {
    const auto& all = BatteryChemistries();
    const auto it = std::ranges::find(all, type, &BatteryChemistry::type);
    return it == all.end() ? all.front() : *it;
}

std::optional<BatteryType> BatteryTypeNamed(std::string_view name) {
    const auto& all = BatteryChemistries();
    const auto it = std::ranges::find(all, name, &BatteryChemistry::name);
    return it == all.end() ? std::nullopt : std::optional(it->type);
}

} // namespace spark3d::aircraft
