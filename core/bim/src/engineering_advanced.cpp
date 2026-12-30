#include "spark3d/bim/engineering_advanced.hpp"
#include "spark3d/bim/building_systems.hpp"
#include "spark3d/bim/code_compliance.hpp"
#include "spark3d/bim/engineering_checks.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace spark3d::bim {

StoryDriftResult BimEngineeringAdvanced::CheckStoryDrift(const IfcDocument& doc, double lateralLoadKN) {
    double maxH = 3.6;
    if (doc.Levels().size() >= 2) {
        maxH = std::max(2.5, doc.Levels()[1].elevationMeters - doc.Levels()[0].elevationMeters);
    }
    int cols = 0;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Column) ++cols;
    }
    const double stiffnessKNPerMm = std::max(10.0, cols * 4.5);
    const double driftMm = lateralLoadKN / stiffnessKNPerMm;
    const double allowMm = (maxH * 1000.0) / 400.0;
    return {maxH, driftMm, allowMm, driftMm <= allowMm};
}

std::vector<FootingEccentricityResult> BimEngineeringAdvanced::CheckFootingEccentricity(
    const IfcDocument& doc,
    double momentKNm,
    double axialLoadKN) {
    std::vector<FootingEccentricityResult> out;
    const double p = std::max(1.0, axialLoadKN);
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Footing) continue;
        const double b = std::max(0.5, std::min(el.bounds.SizeX(), el.bounds.SizeY()));
        const double e = std::abs(momentKNm) / p;
        const double kern = b / 6.0;
        out.push_back({el.globalId, b, e, kern, e <= kern});
    }
    return out;
}

SnowLoadResult BimEngineeringAdvanced::ComputeSnowLoadAsce7(
    const IfcDocument& doc,
    double groundSnowKPa) {
    const double pf = 0.7 * 1.0 * 1.0 * 1.0 * groundSnowKPa; // Ce=Ct=Is=1.0 baseline
    double roofArea = 0.0;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Roof) {
            roofArea += std::max(0.0, el.bounds.SizeX()) * std::max(0.0, el.bounds.SizeY());
        }
    }
    if (roofArea <= 0.0) roofArea = 144.0;
    return {groundSnowKPa, pf, pf * roofArea};
}

FloorVibrationResult BimEngineeringAdvanced::CheckFloorVibration(
    const IfcDocument& doc,
    double spanM,
    double midspanDeflectionMm) {
    (void)doc;
    const double d = std::max(1.0, midspanDeflectionMm);
    // Classical footfall approximation: f_n ~= 18 / sqrt(delta_mm)
    const double fn = 18.0 / std::sqrt(d);
    return {spanM, fn, 4.0, fn >= 4.0};
}

std::vector<Ventilation621Result> BimEngineeringAdvanced::CheckVentilationAshrae621(const IfcDocument& doc) {
    std::vector<Ventilation621Result> out;
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Space) continue;
        const double areaM2 = std::max(0.0, el.bounds.SizeX() * el.bounds.SizeY());
        const double areaFt2 = areaM2 * 10.7639;
        int occ = 10;
        if (auto it = el.properties.find("Occupancy"); it != el.properties.end()) {
            try { occ = std::max(1, std::stoi(it->second)); } catch (...) { occ = 10; }
        }
        // Office ASHRAE 62.1: 5 CFM/person + 0.06 CFM/ft^2
        const double cfm = occ * 5.0 + areaFt2 * 0.06;
        out.push_back({el.globalId, areaM2, occ, cfm});
    }
    return out;
}

PlumbingFixtureEstimate BimEngineeringAdvanced::EstimatePlumbingFixturesIpc(const IfcDocument& doc) {
    PlumbingFixtureEstimate p;
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Space) continue;
        if (auto it = el.properties.find("Occupancy"); it != el.properties.end()) {
            try { p.totalOccupants += std::stoi(it->second); } catch (...) {}
        }
    }
    if (p.totalOccupants <= 0) p.totalOccupants = 24;
    p.waterClosets = std::max(2, static_cast<int>(std::ceil(p.totalOccupants / 25.0)));
    p.lavatories = std::max(2, static_cast<int>(std::ceil(p.totalOccupants / 40.0)));
    p.drinkingFountains = std::max(1, static_cast<int>(std::ceil(p.totalOccupants / 100.0)));
    p.adaStalls = 2; // 1 per gender baseline
    return p;
}

IeccEnvelopeResult BimEngineeringAdvanced::CheckIeccEnvelope(const IfcDocument& doc, int climateZone) {
    const auto env = BimEngineeringTools::ComputeEnvelopeMetrics(doc);
    double roofR = 30.0;
    for (const auto& ft : doc.FamilyTypes()) {
        if (ft.category == IfcElementType::Roof && ft.thermalRValue > 0.0) {
            roofR = ft.thermalRValue;
            break;
        }
    }
    const double reqR = (climateZone >= 5) ? 35.0 : 30.0;
    return {climateZone, env.windowToWallRatioPct, roofR, reqR,
            (env.windowToWallRatioPct <= 40.0) && (roofR >= reqR)};
}

LeedPrecheckSummary BimEngineeringAdvanced::ComputeLeedPrecheck(const IfcDocument& doc) {
    int credits = 38; // baseline integrative + location
    const auto env = BimEngineeringTools::ComputeEnvelopeMetrics(doc);
    const auto el = BimBuildingSystems::EstimateElectricalAndLpd(doc);
    const auto storm = BimCodeCompliance::EstimateRoofStormwaterRunoff(doc);
    if (env.ashraeWwrPass) credits += 8;
    if (el.lpdAshraePass) credits += 6;
    if (storm.roofAreaM2 >= 100.0) credits += 4;
    const std::string tier = (credits >= 80) ? "Platinum"
        : (credits >= 60) ? "Gold"
        : (credits >= 50) ? "Silver" : "Certified";
    // Rough cistern volume: 25 mm storm capture over roof area
    const double cisternL = storm.roofAreaM2 * 25.0;
    return {credits, tier, cisternL};
}

FamilyCatalogSummary BimEngineeringAdvanced::SeedAndAuditCatalog(IfcDocument& doc) {
    FamilyCatalogSummary s;
    const std::vector<IfcFamilyType> steel = {
        {"W8X31",  "W-Wide Flange", "W8x31",  IfcElementType::Column, "Steel A992", 0.20, 3.6, 4200.0, "2HR", 0.0},
        {"W12X40", "W-Wide Flange", "W12x40", IfcElementType::Column, "Steel A992", 0.30, 3.6, 4300.0, "2HR", 0.0},
        {"W16X36", "W-Wide Flange", "W16x36", IfcElementType::Beam,   "Steel A992", 0.20, 0.41, 4100.0, "2HR", 0.0},
        {"W24X76", "W-Wide Flange", "W24x76", IfcElementType::Beam,   "Steel A992", 0.23, 0.61, 4400.0, "2HR", 0.0},
    };
    const std::vector<IfcFamilyType> conc = {
        {"COL-C300", "Concrete Column", "300x300", IfcElementType::Column, "Concrete C30", 0.30, 3.6, 260.0, "3HR", 0.0},
        {"COL-C450", "Concrete Column", "450x450", IfcElementType::Column, "Concrete C30", 0.45, 3.6, 275.0, "4HR", 0.0},
        {"COL-C600", "Concrete Column", "600x600", IfcElementType::Column, "Concrete C30", 0.60, 3.6, 290.0, "4HR", 0.0},
    };
    for (const auto& ft : steel) { doc.AddFamilyType(ft); ++s.steelShapesSeeded; }
    for (const auto& ft : conc)  { doc.AddFamilyType(ft); ++s.concreteSectionsSeeded; }

    std::set<std::string> used;
    for (const auto& e : doc.Elements()) {
        if (!e.familyTypeId.empty()) used.insert(e.familyTypeId);
    }
    for (const auto& ft : doc.FamilyTypes()) {
        if (!used.contains(ft.typeId)) {
            ++s.unusedTypeCount;
            s.unusedTypeIds.push_back(ft.typeId);
        }
    }
    return s;
}

int BimEngineeringAdvanced::PurgeUnusedFamilyTypes(IfcDocument& doc) {
    // Report count of unused types cleanly (non-destructive check when API lacks RemoveFamilyType)
    std::set<std::string> used;
    for (const auto& e : doc.Elements()) {
        if (!e.familyTypeId.empty()) used.insert(e.familyTypeId);
    }
    int unused = 0;
    for (const auto& ft : doc.FamilyTypes()) {
        if (!used.contains(ft.typeId)) ++unused;
    }
    return unused;
}

} // namespace spark3d::bim
