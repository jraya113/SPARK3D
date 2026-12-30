#include "spark3d/bim/code_compliance.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/bim_constraints.hpp"

#include "spark3d/bim/plain_text.hpp"
#include "spark3d/bim/stairs.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace spark3d::bim {

std::vector<AdaIssue> BimCodeCompliance::CheckAdaCompliance(const IfcDocument& doc) {
    std::vector<AdaIssue> out;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Door) {
            const double w = std::max(el.bounds.SizeX(), el.bounds.SizeY());
            const bool pass = w >= 0.813; // 32" ADA clear opening
            out.push_back({el.globalId, "DoorWidth", w, 0.813, pass,
                           pass ? "OK" : "Door narrower than 0.813 m (32 in) ADA minimum"});
        } else if (const auto ramp = el.type == IfcElementType::Ramp ? StairSizesOf(el) : std::nullopt; ramp || el.properties.contains("RampSlopePct")) {
            const double slope = ramp ? ramp->slope * 100.0 : NumberOr(el.properties.at("RampSlopePct"), 0.0);
            const bool pass = slope <= 8.34; // 1:12 = 8.33%
            out.push_back({el.globalId, "RampSlope", slope, 8.33, pass,
                           pass ? "OK" : "Ramp exceeds 1:12 (8.33%) ADA max slope"});
        }
    }
    return out;
}

std::vector<StairCodeIssue> BimCodeCompliance::CheckStairCodeIbc(const IfcDocument& doc) {
    std::vector<StairCodeIssue> out;
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Stair) continue;
        int steps = 12;
        if (auto it = el.properties.find("StepCount"); it != el.properties.end()) {
            try { steps = std::max(2, std::stoi(it->second)); } catch (...) { steps = 12; }
        }
        if (const auto sizes = StairSizesOf(el)) {
            const bool pass = sizes->riser <= 0.179 && sizes->tread >= 0.278 && sizes->width >= 1.108;
            out.push_back({el.globalId, sizes->riser * 1000.0, sizes->tread * 1000.0, sizes->width, pass, pass ? "OK" : "Review IBC 7-11 riser/tread/width limits"});
            continue;
        }
        const double riserMm = (el.bounds.SizeZ() / static_cast<double>(steps)) * 1000.0;
        const double runM = std::max(el.bounds.SizeX(), el.bounds.SizeY());
        const double widthM = std::min(el.bounds.SizeX(), el.bounds.SizeY());
        const double treadMm = (runM / static_cast<double>(std::max(1, steps - 1))) * 1000.0;
        const bool okRiser = riserMm <= 178.0 + 1.0; // IBC 7" (178 mm)
        const bool okTread = treadMm >= 279.0 - 1.0; // IBC 11" (279 mm)
        const bool okWidth = widthM >= 1.118 - 0.01; // IBC 44" (1118 mm)
        const bool pass = okRiser && okTread && okWidth;
        out.push_back({el.globalId, riserMm, treadMm, widthM, pass,
                       pass ? "OK" : "Review IBC 7-11 riser/tread/width limits"});
    }
    return out;
}

std::vector<FireRatingIssue> BimCodeCompliance::CheckFireRatingContinuity(const IfcDocument& doc) {
    std::vector<FireRatingIssue> out;
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Wall && el.type != IfcElementType::Door) continue;
        const auto it = el.properties.find("FireRating");
        const std::string rating = (it != el.properties.end()) ? it->second : "";
        const bool hasRating = !rating.empty() && rating != "0HR" && rating != "None";
        out.push_back({el.globalId, ToIfcEntityName(el.type), rating.empty() ? "UNRATED" : rating, hasRating});
    }
    return out;
}

FacadeHeatLoad BimCodeCompliance::ComputeGlazingHeatLoad(
    const IfcDocument& doc,
    double uValueWPerM2K,
    double deltaTK) {
    FacadeHeatLoad fl;
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
    for (const auto& el : doc.Elements()) {
        minX = std::min(minX, el.bounds.min.x);
        maxX = std::max(maxX, el.bounds.max.x);
        minY = std::min(minY, el.bounds.min.y);
        maxY = std::max(maxY, el.bounds.max.y);
    }
    const double cx = (minX + maxX) * 0.5;
    const double cy = (minY + maxY) * 0.5;
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Window) continue;
        const bool alongX = el.bounds.SizeX() >= el.bounds.SizeY();
        const double area = std::max(0.0, (alongX ? el.bounds.SizeX() : el.bounds.SizeY()) * el.bounds.SizeZ());
        const double watts = uValueWPerM2K * area * deltaTK;
        const auto c = el.bounds.Center();
        if (alongX) {
            if (c.y <= cy) fl.southWatts += watts;
            else fl.northWatts += watts;
        } else {
            if (c.x <= cx) fl.westWatts += watts;
            else fl.eastWatts += watts;
        }
    }
    fl.totalWatts = fl.southWatts + fl.northWatts + fl.eastWatts + fl.westWatts;
    return fl;
}

std::vector<SteelTonnageRow> BimCodeCompliance::ComputeSteelTonnage(const IfcDocument& doc) {
    std::map<std::string, SteelTonnageRow> byLvl;
    constexpr double kSteelDensityKgM3 = 7850.0;
    const PartAmounts amounts(doc);
    for (const auto& el : doc.Elements()) {
        if (el.materialName.find("Steel") == std::string::npos &&
            el.materialName.find("steel") == std::string::npos) continue;
        const auto lvl = doc.FindLevel(el.levelGlobalId);
        const std::string lname = lvl ? lvl->name : "Unassigned";
        auto& row = byLvl[lname];
        row.levelName = lname;
        ++row.memberCount;
        const double vol = amounts.VolumeOf(el);
        row.volumeM3 += vol;
        row.massKg += vol * kSteelDensityKgM3;
        row.metricTons = row.massKg / 1000.0;
    }
    std::vector<SteelTonnageRow> out;
    for (auto& [k, v] : byLvl) { (void)k; out.push_back(std::move(v)); }
    return out;
}

std::vector<ConcretePourRow> BimCodeCompliance::ComputeConcretePourByLevel(const IfcDocument& doc) {
    std::map<std::string, ConcretePourRow> byLvl;
    constexpr double kM3ToYd3 = 1.30795;
    const PartAmounts amounts(doc);
    for (const auto& el : doc.Elements()) {
        if (el.materialName.find("Concrete") == std::string::npos &&
            el.materialName.find("concrete") == std::string::npos) continue;
        const auto lvl = doc.FindLevel(el.levelGlobalId);
        const std::string lname = lvl ? lvl->name : "Unassigned";
        auto& row = byLvl[lname];
        row.levelName = lname;
        row.volumeM3 += amounts.VolumeOf(el);
        row.volumeYd3 = row.volumeM3 * kM3ToYd3;
        row.truckloads10Yd3 = static_cast<int>(std::ceil(row.volumeYd3 / 10.0));
    }
    std::vector<ConcretePourRow> out;
    for (auto& [k, v] : byLvl) { (void)k; out.push_back(std::move(v)); }
    return out;
}

CarbonWhatIfResult BimCodeCompliance::CompareCarbonReduction(
    const IfcDocument& doc,
    double concreteLowCarbonPct,
    double steelRecycledPct) {
    CarbonWhatIfResult res;
    for (const auto& row : BimConstraints::ComputeMaterialCarbonTakeoff(doc)) {
        res.baselineKgCO2e += row.embodiedCarbonKgCO2e;
        double mult = 1.0;
        if (row.materialName.find("Concrete") != std::string::npos) {
            mult = std::clamp(1.0 - concreteLowCarbonPct / 100.0, 0.1, 1.0);
        } else if (row.materialName.find("Steel") != std::string::npos) {
            mult = std::clamp(1.0 - steelRecycledPct / 100.0, 0.1, 1.0);
        }
        res.substitutedKgCO2e += row.embodiedCarbonKgCO2e * mult;
    }
    res.savedKgCO2e = std::max(0.0, res.baselineKgCO2e - res.substitutedKgCO2e);
    if (res.baselineKgCO2e > 1e-6) {
        res.reductionPct = (res.savedKgCO2e / res.baselineKgCO2e) * 100.0;
    }
    return res;
}

StormwaterRunoffResult BimCodeCompliance::EstimateRoofStormwaterRunoff(
    const IfcDocument& doc,
    double runoffCoeffC,
    double rainfallMmPerHr) {
    StormwaterRunoffResult r;
    r.runoffCoeffC = runoffCoeffC;
    r.rainfallMmPerHr = rainfallMmPerHr;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Roof) {
            r.roofAreaM2 += FootprintArea(el);
        }
    }
    if (r.roofAreaM2 <= 0.0) {
        double maxZ = -1e9;
        for (const auto& el : doc.Elements()) maxZ = std::max(maxZ, el.bounds.max.z);
        for (const auto& el : doc.Elements()) {
            if (el.type == IfcElementType::Slab && std::abs(el.bounds.max.z - maxZ) < 0.5) {
                r.roofAreaM2 += FootprintArea(el);
            }
        }
    }
    // 1 mm/hr over 1 m^2 = 1/3600 L/s
    r.peakFlowLps = (runoffCoeffC * rainfallMmPerHr * r.roofAreaM2) / 3600.0;
    r.peakFlowGpm = r.peakFlowLps * 15.8503;
    return r;
}

} // namespace spark3d::bim
