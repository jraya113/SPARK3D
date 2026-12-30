#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

struct AdaIssue {
    std::string globalId;
    std::string kind;    // "DoorWidth" or "RampSlope"
    double measured = 0.0;
    double limit = 0.0;
    bool pass = true;
    std::string message;
};

struct StairCodeIssue {
    std::string globalId;
    double riserHeightMm = 0.0;
    double treadDepthMm = 0.0;
    double widthM = 0.0;
    bool pass = true;
    std::string message;
};

struct FireRatingIssue {
    std::string globalId;
    std::string entity;
    std::string rating;
    bool pass = true;
};

struct FacadeHeatLoad {
    double southWatts = 0.0;
    double northWatts = 0.0;
    double eastWatts = 0.0;
    double westWatts = 0.0;
    double totalWatts = 0.0;
};

struct SteelTonnageRow {
    std::string levelName;
    int memberCount = 0;
    double volumeM3 = 0.0;
    double massKg = 0.0;
    double metricTons = 0.0;
};

struct ConcretePourRow {
    std::string levelName;
    double volumeM3 = 0.0;
    double volumeYd3 = 0.0;
    int truckloads10Yd3 = 0;
};

struct CarbonWhatIfResult {
    double baselineKgCO2e = 0.0;
    double substitutedKgCO2e = 0.0;
    double savedKgCO2e = 0.0;
    double reductionPct = 0.0;
};

struct StormwaterRunoffResult {
    double roofAreaM2 = 0.0;
    double runoffCoeffC = 0.90;
    double rainfallMmPerHr = 50.0;
    double peakFlowLps = 0.0; // Liters per second (Q = C*i*A / 3600)
    double peakFlowGpm = 0.0;
};

/// Pure headless C++20 Code Compliance, Quantity Estimating & Sustainability Engine (zero Qt).
class BimCodeCompliance {
public:
    [[nodiscard]] static std::vector<AdaIssue> CheckAdaCompliance(const IfcDocument& doc);
    [[nodiscard]] static std::vector<StairCodeIssue> CheckStairCodeIbc(const IfcDocument& doc);
    [[nodiscard]] static std::vector<FireRatingIssue> CheckFireRatingContinuity(const IfcDocument& doc);
    [[nodiscard]] static FacadeHeatLoad ComputeGlazingHeatLoad(
        const IfcDocument& doc,
        double uValueWPerM2K = 2.1,
        double deltaTK = 18.0);
    [[nodiscard]] static std::vector<SteelTonnageRow> ComputeSteelTonnage(const IfcDocument& doc);
    [[nodiscard]] static std::vector<ConcretePourRow> ComputeConcretePourByLevel(const IfcDocument& doc);
    [[nodiscard]] static CarbonWhatIfResult CompareCarbonReduction(
        const IfcDocument& doc,
        double concreteLowCarbonPct = 30.0,
        double steelRecycledPct = 25.0);
    [[nodiscard]] static StormwaterRunoffResult EstimateRoofStormwaterRunoff(
        const IfcDocument& doc,
        double runoffCoeffC = 0.90,
        double rainfallMmPerHr = 50.0);
};

} // namespace spark3d::bim
