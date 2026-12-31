#pragma once

#include "spark3d/simulation/printing.hpp"
#include "spark3d/simulation/study.hpp"

#include <algorithm>
#include <string>

namespace spark3d::ui::desktop {

/// "Force 2" when the study has a "Force 1" already.
template <typename Items>
std::string FreshName(const Items& items, const std::string& title) {
    for (int number = 1;; ++number) {
        std::string name = title + " " + std::to_string(number);
        if (std::none_of(items.begin(), items.end(), [&](const auto& item) { return item.name == name; })) {
            return name;
        }
    }
}

/// The temperatures for the plastic of the study, where they are known.
inline void UseCommonHeat(simulation::Study& study) {
    if (const auto* heat = simulation::HeatFor(study.material.name)) {
        const double grip = study.printing.heat.grip;
        study.printing.heat = *heat;
        study.printing.heat.grip = grip;
    }
}

} // namespace spark3d::ui::desktop
