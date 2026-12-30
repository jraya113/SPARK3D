#include "spark3d/bim/building_systems.hpp"
#include "spark3d/bim/project_report.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::bim {

namespace {

double TotalSlabArea(const IfcDocument& doc) {
    double a = 0.0;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Slab) {
            a += std::max(0.0, el.bounds.SizeX()) * std::max(0.0, el.bounds.SizeY());
        }
    }
    return a;
}

} // namespace

std::vector<BeamShearResult> BimBuildingSystems::CheckBeamShear(
    const IfcDocument& doc,
    double uniformLoadKNPerM,
    double shearCapacityKN) {
    std::vector<BeamShearResult> out;
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Beam) continue;
        const double span = std::max(el.bounds.SizeX(), el.bounds.SizeY());
        const double vu = (uniformLoadKNPerM * span) * 0.5;
        out.push_back({el.globalId, vu, shearCapacityKN, vu <= shearCapacityKN});
    }
    return out;
}

std::vector<PunchingShearResult> BimBuildingSystems::CheckPunchingShear(
    const IfcDocument& doc,
    double slabGravityKPa,
    double slabThicknessM) {
    std::vector<const IfcElement*> cols;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Column) cols.push_back(&el);
    }
    std::vector<PunchingShearResult> out;
    if (cols.empty()) return out;
    const double slabArea = TotalSlabArea(doc);
    const double vu = (slabArea / static_cast<double>(cols.size())) * slabGravityKPa;
    const double d = std::max(0.10, slabThicknessM - 0.04);
    // Approximate ACI punching capacity for 0.30m column + d/2 critical perimeter
    const double b0 = 4.0 * (0.30 + d);
    const double capKN = 0.75 * 0.33 * std::sqrt(30.0) * (b0 * d) * 1000.0;
    for (const auto* col : cols) {
        out.push_back({col->globalId, vu, capKN, vu <= capKN});
    }
    return out;
}

SprinklerEstimate BimBuildingSystems::EstimateSprinklersNfpa13(const IfcDocument& doc) {
    SprinklerEstimate s;
    s.totalFloorAreaM2 = TotalSlabArea(doc);
    s.headCount = static_cast<int>(std::ceil(s.totalFloorAreaM2 / s.coveragePerHeadM2));
    return s;
}

ElectricalLoadEstimate BimBuildingSystems::EstimateElectricalAndLpd(const IfcDocument& doc) {
    ElectricalLoadEstimate e;
    e.totalFloorAreaM2 = TotalSlabArea(doc);
    e.lpdWPerM2 = 8.6; // Modern LED commercial office baseline
    e.lightingWatts = e.totalFloorAreaM2 * e.lpdWPerM2;
    // Rough commercial power density (~55 W/m^2 total connected @ 0.9 pf)
    e.totalKva = (e.totalFloorAreaM2 * 55.0) / 900.0;
    e.recommendedPanelCircuits = std::max(12, static_cast<int>(std::ceil(e.totalKva / 1.8)));
    e.lpdAshraePass = (e.lpdWPerM2 <= 10.6); // ASHRAE 90.1 office limit ~10.6 W/m^2
    return e;
}

ThermalEnergyEstimate BimBuildingSystems::EstimateThermalPvAndLcc(const IfcDocument& doc) {
    ThermalEnergyEstimate t;
    double wallArea = 0.0, winArea = 0.0, roofArea = 0.0;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Wall) {
            wallArea += std::max(el.bounds.SizeX(), el.bounds.SizeY()) * el.bounds.SizeZ();
        } else if (el.type == IfcElementType::Window) {
            winArea += std::max(el.bounds.SizeX(), el.bounds.SizeY()) * el.bounds.SizeZ();
        } else if (el.type == IfcElementType::Roof) {
            roofArea += std::max(0.0, el.bounds.SizeX()) * std::max(0.0, el.bounds.SizeY());
        }
    }
    const double slabArea = std::max(1.0, TotalSlabArea(doc));
    t.totalUaWPerK = wallArea * 0.35 + winArea * 2.1 + roofArea * 0.19;
    t.estimatedEuiKwhPerM2Yr = 95.0 + (winArea / slabArea) * 85.0;
    // Rooftop solar PV: 65% usable area * 0.18 kWp/m^2
    t.rooftopPvKwp = roofArea * 0.65 * 0.18;
    t.rooftopPvAnnualMwh = t.rooftopPvKwp * 1.35; // avg yield
    const auto sum = BimProjectReport::ComputeSummary(doc);
    const double annualEnergyCost = slabArea * t.estimatedEuiKwhPerM2Yr * 0.14;
    // Simple 30-yr discounted PV factor ~15.37 (5% discount rate)
    t.lifecycle30YrNpvUsd = sum.totalEstimatedCost + annualEnergyCost * 15.37;
    return t;
}

double BimBuildingSystems::EstimateRoomRt60Seconds(double volumeM3, double avgAbsorptionAlpha) {
    if (volumeM3 <= 0.1 || avgAbsorptionAlpha <= 0.01) return 0.0;
    // Approximate surface area of box-like room S ~= 6 * V^(2/3)
    const double surfaceArea = 6.0 * std::pow(volumeM3, 2.0 / 3.0);
    return (0.161 * volumeM3) / (surfaceArea * avgAbsorptionAlpha);
}

} // namespace spark3d::bim
