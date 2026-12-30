#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

struct StoryDriftResult {
    double storyHeightM = 0.0;
    double lateralDriftMm = 0.0;
    double allowableDriftMm = 0.0; // h / 400 typical wind limit
    bool pass = true;
};

struct FootingEccentricityResult {
    std::string footingGlobalId;
    double footingWidthM = 0.0;
    double eccentricityM = 0.0;
    double kernLimitM = 0.0; // B / 6
    bool pass = true;
};

struct SnowLoadResult {
    double groundSnowKPa = 1.44; // ~30 psf default
    double flatRoofSnowKPa = 0.0;
    double totalRoofSnowKN = 0.0;
};

struct FloorVibrationResult {
    double spanM = 0.0;
    double fundamentalFreqHz = 0.0;
    double minComfortHz = 4.0;
    bool pass = true;
};

struct Ventilation621Result {
    std::string spaceGlobalId;
    double floorAreaM2 = 0.0;
    int occupants = 0;
    double requiredOutdoorCfm = 0.0;
};

struct PlumbingFixtureEstimate {
    int totalOccupants = 0;
    int waterClosets = 0;
    int lavatories = 0;
    int drinkingFountains = 0;
    int adaStalls = 0;
};

struct IeccEnvelopeResult {
    int climateZone = 4;
    double avgWwrPct = 0.0;
    double roofRValue = 30.0;
    double requiredRoofR = 30.0;
    bool pass = true;
};

struct LeedPrecheckSummary {
    int estimatedCredits = 0;
    std::string projectedTier; // "Certified", "Silver", "Gold", "Platinum"
    double rainwaterCisternL = 0.0;
};

struct FamilyCatalogSummary {
    int steelShapesSeeded = 0;
    int concreteSectionsSeeded = 0;
    int unusedTypeCount = 0;
    std::vector<std::string> unusedTypeIds;
};

/// Pure headless C++20 Advanced Structural, MEP, Energy, Sustainability & Catalog Engine (zero Qt).
class BimEngineeringAdvanced {
public:
    [[nodiscard]] static StoryDriftResult CheckStoryDrift(const IfcDocument& doc, double lateralLoadKN = 120.0);
    [[nodiscard]] static std::vector<FootingEccentricityResult> CheckFootingEccentricity(
        const IfcDocument& doc,
        double momentKNm = 18.0,
        double axialLoadKN = 220.0);
    [[nodiscard]] static SnowLoadResult ComputeSnowLoadAsce7(
        const IfcDocument& doc,
        double groundSnowKPa = 1.44);
    [[nodiscard]] static FloorVibrationResult CheckFloorVibration(
        const IfcDocument& doc,
        double spanM = 6.0,
        double midspanDeflectionMm = 12.0);
    [[nodiscard]] static std::vector<Ventilation621Result> CheckVentilationAshrae621(const IfcDocument& doc);
    [[nodiscard]] static PlumbingFixtureEstimate EstimatePlumbingFixturesIpc(const IfcDocument& doc);
    [[nodiscard]] static IeccEnvelopeResult CheckIeccEnvelope(const IfcDocument& doc, int climateZone = 4);
    [[nodiscard]] static LeedPrecheckSummary ComputeLeedPrecheck(const IfcDocument& doc);
    [[nodiscard]] static FamilyCatalogSummary SeedAndAuditCatalog(IfcDocument& doc);
    [[nodiscard]] static int PurgeUnusedFamilyTypes(IfcDocument& doc);
};

} // namespace spark3d::bim
