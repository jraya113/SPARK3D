#include "spark3d/electronics/heat.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace spark3d::electronics {

DeviceHeat HeatOf(const Device& device, const CircuitResult& result) {
    std::set<std::string> references;
    for (const auto& component : device.components) {
        references.insert(component.reference);
    }
    std::map<std::string, double> heat;
    std::set<std::string> partial;
    std::set<std::string> movers;
    double rest = 0.0; // What the supplies deliver and no other part takes
    for (const auto& part : result.parts) {
        // Batteries are components and supplies are not, but neither gets warm from what it delivers.
        if (part.power == CircuitPart::Power::Delivered) {
            rest += part.averageProduct;
            continue;
        }
        if (part.power == CircuitPart::Power::Partial) {
            partial.insert(part.reference);
            continue;
        }
        rest -= part.averageProduct;
        if (part.power == CircuitPart::Power::Work) {
            movers.insert(part.reference);
        } else if (part.power == CircuitPart::Power::Heat && references.contains(part.reference)) {
            heat[part.reference] += part.averageProduct;
        }
    }
    DeviceHeat out;
    rest = std::max(rest, 0.0);
    if (partial.size() == 1) {
        heat[*partial.begin()] += rest;
    } else if (!partial.empty()) {
        out.unknown.assign(partial.begin(), partial.end());
        out.unknownWatts = rest;
    }
    out.movers.assign(movers.begin(), movers.end());
    for (const auto& [reference, watts] : heat) {
        if (watts > 1.0e-6) { // Less warms nothing.
            out.components.push_back({reference, watts});
        }
    }
    std::ranges::stable_sort(out.components, std::ranges::greater{}, &ComponentHeat::watts);
    return out;
}

double BoardConductivity(double thicknessMm, int copperLayers, double coverage) {
    constexpr double kCopper = 385.0;
    constexpr double kGlassFiber = 0.3;
    constexpr double kLayerMm = 0.035;
    if (!(thicknessMm > 0.0)) {
        return kGlassFiber;
    }
    const double copper = std::clamp(copperLayers * kLayerMm * std::clamp(coverage, 0.0, 1.0) / thicknessMm, 0.0, 1.0);
    return kGlassFiber * (1.0 - copper) + kCopper * copper;
}

} // namespace spark3d::electronics
