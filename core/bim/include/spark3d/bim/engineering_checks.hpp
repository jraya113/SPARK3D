#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::bim {

struct BeamCheckResult {
    std::string globalId;
    std::string name;
    double spanMeters = 0.0;
    double maxDeflectionMeters = 0.0;
    double allowableDeflectionMeters = 0.0; // L / 360 live+dead default
    double maxBendingStressMPa = 0.0;
    double yieldStrengthMPa = 345.0; // A992 steel default
    bool deflectionPass = false;
    bool stressPass = false;
    bool overallPass = false;
};

struct DuctSizingResult {
    std::string globalId;
    std::string name;
    double crossSectionAreaM2 = 0.0;
    double airflowCfm = 0.0;
    double velocityFpm = 0.0;
    double maxRecommendedFpm = 1500.0; // Typical commercial trunk duct limit
    double hydraulicDiameterM = 0.0;
    double frictionLossPaPerM = 0.0;   // Darcy-Weisbach galvanized steel rough estimate
    double totalPressureDropPa = 0.0;
    bool velocityPass = false;
};

struct MepFitting {
    std::string elementAGlobalId;
    std::string elementBGlobalId;
    std::string fittingType; // "Elbow 90", "Coupling", etc.
    Vec3 junction{};
};

struct ColumnFootingLoadResult {
    std::string footingGlobalId;
    std::string columnGlobalId;
    double tributaryAreaM2 = 0.0;
    double factoredLoadKN = 0.0;
    double footingAreaM2 = 0.0;
    double bearingPressureKPa = 0.0;
    double allowableBearingKPa = 143.6; // ~3000 PSF default
    double recommendedSideM = 0.0;     // Recommended square footing side for bearing
    bool bearingPass = false;
};

struct PipeSizingResult {
    int occupantLoad = 0;
    double wsfuEstimate = 0.0;
    double dfuEstimate = 0.0;
    double peakGpm = 0.0;
    double recommendedSupplyDiaMm = 25.0;
    double recommendedDrainDiaMm = 75.0;
};

struct DaylightWfrResult {
    std::string levelGlobalId;
    std::string levelName;
    double floorAreaM2 = 0.0;
    double glazingAreaM2 = 0.0;
    double wfrPct = 0.0;
    double minRequiredPct = 8.0; // IBC 1205.2 natural light baseline
    bool pass = false;
};

struct ColumnAxialCheckResult {
    std::string globalId;
    std::string name;
    double heightM = 0.0;
    double slendernessKLr = 0.0;
    double factoredLoadKN = 0.0;
    double capacityKN = 0.0;
    double utilization = 0.0;
    bool pass = false;
};

struct FanPowerSummary {
    double totalAirflowCfm = 0.0;
    double worstPressureDropPa = 0.0;
    double worstPressureDropInWg = 0.0;
    double estimatedFanPowerKW = 0.0;
    double estimatedFanPowerHp = 0.0;
};

struct FacadeWwrBreakdown {
    double southWallM2 = 0.0, southWindowM2 = 0.0, southWwrPct = 0.0;
    double northWallM2 = 0.0, northWindowM2 = 0.0, northWwrPct = 0.0;
    double eastWallM2 = 0.0,  eastWindowM2 = 0.0,  eastWwrPct = 0.0;
    double westWallM2 = 0.0,  westWindowM2 = 0.0,  westWwrPct = 0.0;
};

struct EgressCheckResult {
    std::string spaceGlobalId;
    std::string spaceName;
    std::string nearestDoorId;
    double travelDistanceM = 0.0;
    double maxAllowedM = 60.96; // ~200 ft unsprinklered IBC baseline
    bool pass = false;
};

struct EnvelopeMetrics {
    double grossWallAreaM2 = 0.0;
    double grossWindowAreaM2 = 0.0;
    double windowToWallRatioPct = 0.0;
    double maxAllowedWwrPct = 40.0;    // ASHRAE 90.1 prescriptive limit
    double assumedWindowUValue = 2.1;  // W/(m^2*K) double low-E default
    double assumedShgc = 0.38;
    bool ashraeWwrPass = true;
    double slabDeadLoadKN = 0.0;       // Concrete unit weight ~24 kN/m^3 default
    double estCoolingLoadBtuHr = 0.0;  // Rough rule-of-thumb cooling sizing
};

struct LateralLoadCheckResult {
    double buildingHeightM = 0.0;
    double seismicWeightKN = 0.0;
    double seismicBaseShearKN = 0.0;
    double windBaseShearKN = 0.0;
    double governingBaseShearKN = 0.0;
    int shearWallCount = 0;
    int columnCount = 0;
    double estimatedCapacityKN = 0.0;
    bool adequate = false;
};

/// Pure headless C++20 Revit-style Schedule CSV exporters and quick engineering checks.
class BimEngineeringTools {
public:
    // --- Schedule CSV Exports ---
    [[nodiscard]] static std::string ExportQtoScheduleCsv(const IfcDocument& doc);
    [[nodiscard]] static std::string ExportDoorWindowScheduleCsv(const IfcDocument& doc);
    [[nodiscard]] static std::string ExportRoomAreaScheduleCsv(const IfcDocument& doc);
    [[nodiscard]] static std::string ExportStructuralMemberScheduleCsv(const IfcDocument& doc);

    // --- Simply-supported Beam Quick Check (delta = 5wL^4 / 384EI, sigma = Mc / I) ---
    [[nodiscard]] static std::vector<BeamCheckResult> CheckBeams(
        const IfcDocument& doc,
        double uniformLoadNPerM = 5000.0,
        double youngModulusPa = 200.0e9,
        double inertiaM4 = 8.3e-5,   // ~W14x22 strong axis
        double sectionModulusM3 = 4.75e-4,
        double yieldStrengthMPa = 345.0);

    // --- ASHRAE Trunk Duct Velocity Check (V_fpm = CFM / Area_ft2) ---
    [[nodiscard]] static std::vector<DuctSizingResult> CheckDuctVelocities(
        const IfcDocument& doc,
        double defaultAirflowCfm = 1200.0,
        double maxRecommendedFpm = 1500.0);

    // --- MEP Fitting / Elbow Auto-Detection ---
    [[nodiscard]] static std::vector<MepFitting> DetectMepFittings(
        const IfcDocument& doc,
        double toleranceM = 0.35);

    // --- Column-to-Footing Gravity Load Takedown & Soil Bearing Check ---
    [[nodiscard]] static std::vector<ColumnFootingLoadResult> CheckColumnFootingLoads(
        const IfcDocument& doc,
        double slabGravityKPa = 7.2,     // ~150 PSF combined dead+live factored approx
        double allowableBearingKPa = 143.6);

    // --- Building Envelope WWR & Gross Slab Dead Load ---
    [[nodiscard]] static EnvelopeMetrics ComputeEnvelopeMetrics(
        const IfcDocument& doc,
        double concreteUnitWeightKNPerM3 = 24.0);

    // --- ASCE 7 Equivalent Lateral Wind & Seismic Base Shear Estimate ---
    [[nodiscard]] static LateralLoadCheckResult CheckLateralBaseShear(
        const IfcDocument& doc,
        double seismicCs = 0.08,
        double windPressureKPa = 1.15);

    // --- Bid-Ready Escalated Cost Estimate CSV (Material + Labor + OH + Contingency) ---
    [[nodiscard]] static std::string ExportEscalatedCostCsv(
        const IfcDocument& doc,
        double laborFactor = 0.35,
        double overheadPct = 0.12,
        double contingencyPct = 0.10);

    // --- Structural Column Buckling & Axial Stress Quick-Check (AISC / Euler est.) ---
    [[nodiscard]] static std::vector<ColumnAxialCheckResult> CheckColumnAxial(
        const IfcDocument& doc,
        double slabGravityKPa = 7.2,
        double sectionAreaM2 = 0.00929, // ~W10x49 (14.4 in^2)
        double radiusOfGyrationM = 0.0645);

    // --- MEP Supply Fan Power & Worst-Case Pressure Drop Summary ---
    [[nodiscard]] static FanPowerSummary ComputeFanPowerSummary(
        const IfcDocument& doc,
        double fanEfficiency = 0.65);

    // --- Cardinal Facade (N/S/E/W) Solar Orientation & WWR Breakdown ---
    [[nodiscard]] static FacadeWwrBreakdown ComputeFacadeWwrBreakdown(
        const IfcDocument& doc);

    // --- IBC-Style Egress / Travel Distance Quick-Check ---
    [[nodiscard]] static std::vector<EgressCheckResult> CheckEgressDistances(
        const IfcDocument& doc,
        double maxAllowedM = 60.96);

    // --- IPC-Style Plumbing Fixture Unit (WSFU/DFU) & Main Pipe Sizing ---
    [[nodiscard]] static PipeSizingResult ComputePipeSizing(const IfcDocument& doc);

    // --- IBC 1205.2 Natural Light Window-to-Floor Ratio (WFR >= 8%) Check ---
    [[nodiscard]] static std::vector<DaylightWfrResult> CheckDaylightWfr(
        const IfcDocument& doc,
        double minRequiredPct = 8.0);

    [[nodiscard]] static Result<bool> WriteCsvFile(
        const std::string& csvContent,
        const std::filesystem::path& outputPath);
};

} // namespace spark3d::bim
