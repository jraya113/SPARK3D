#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

struct BeamShearResult {
    std::string globalId;
    double shearForceKN = 0.0;
    double shearCapacityKN = 0.0;
    bool pass = true;
};

struct PunchingShearResult {
    std::string columnGlobalId;
    double punchingLoadKN = 0.0;
    double capacityKN = 0.0;
    bool pass = true;
};

struct SprinklerEstimate {
    double totalFloorAreaM2 = 0.0;
    double coveragePerHeadM2 = 12.1; // ~130 ft^2 NFPA 13 light hazard
    int headCount = 0;
};

struct ElectricalLoadEstimate {
    double totalFloorAreaM2 = 0.0;
    double lightingWatts = 0.0;
    double lpdWPerM2 = 0.0;
    double totalKva = 0.0;
    int recommendedPanelCircuits = 0;
    bool lpdAshraePass = true;
};

struct ThermalEnergyEstimate {
    double totalUaWPerK = 0.0;
    double estimatedEuiKwhPerM2Yr = 0.0;
    double rooftopPvKwp = 0.0;
    double rooftopPvAnnualMwh = 0.0;
    double lifecycle30YrNpvUsd = 0.0;
};

/// Pure headless C++20 Structural, MEP, Fire, Electrical & Energy Systems Suite (zero Qt).
class BimBuildingSystems {
public:
    [[nodiscard]] static std::vector<BeamShearResult> CheckBeamShear(
        const IfcDocument& doc,
        double uniformLoadKNPerM = 5.0,
        double shearCapacityKN = 180.0);

    [[nodiscard]] static std::vector<PunchingShearResult> CheckPunchingShear(
        const IfcDocument& doc,
        double slabGravityKPa = 7.2,
        double slabThicknessM = 0.25);

    [[nodiscard]] static SprinklerEstimate EstimateSprinklersNfpa13(const IfcDocument& doc);

    [[nodiscard]] static ElectricalLoadEstimate EstimateElectricalAndLpd(const IfcDocument& doc);

    [[nodiscard]] static ThermalEnergyEstimate EstimateThermalPvAndLcc(const IfcDocument& doc);

    [[nodiscard]] static double EstimateRoomRt60Seconds(double volumeM3, double avgAbsorptionAlpha = 0.22);
};

} // namespace spark3d::bim
