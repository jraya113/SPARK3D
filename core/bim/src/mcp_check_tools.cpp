#include "mcp_tools.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/building_systems.hpp"
#include "spark3d/bim/code_compliance.hpp"
#include "spark3d/bim/engineering_advanced.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/structural_detailing.hpp"
#include "spark3d/bim/visualization.hpp"

#include <string>

// Tools that check and calculate.
namespace spark3d::bim::mcp {

namespace {

std::string ColumnLoadTakedown(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& r : BimEngineeringTools::CheckColumnFootingLoads(doc)) {
        arr.push_back({
            {"footing", r.footingGlobalId},
            {"column", r.columnGlobalId},
            {"factoredLoadKN", r.factoredLoadKN},
            {"bearingPressureKPa", r.bearingPressureKPa},
            {"allowableKPa", r.allowableBearingKPa},
            {"pass", r.bearingPass},
        });
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string LateralLoadCheck(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto res = BimEngineeringTools::CheckLateralBaseShear(doc);
    json out = {
        {"buildingHeightM", res.buildingHeightM},
        {"seismicWeightKN", res.seismicWeightKN},
        {"seismicBaseShearKN", res.seismicBaseShearKN},
        {"windBaseShearKN", res.windBaseShearKN},
        {"governingBaseShearKN", res.governingBaseShearKN},
        {"shearWallCount", res.shearWallCount},
        {"columnCount", res.columnCount},
        {"estimatedCapacityKN", res.estimatedCapacityKN},
        {"adequate", res.adequate},
    };
    return MakeToolResult(call.id, out.dump(2)).dump();
}

std::string ColumnAxialCheck(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& c : BimEngineeringTools::CheckColumnAxial(doc)) {
        arr.push_back({
            {"id", c.globalId},
            {"klr", c.slendernessKLr},
            {"loadKN", c.factoredLoadKN},
            {"capacityKN", c.capacityKN},
            {"utilization", c.utilization},
            {"pass", c.pass},
        });
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string EgressCheck(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& e : BimEngineeringTools::CheckEgressDistances(doc)) {
        arr.push_back({
            {"space", e.spaceGlobalId},
            {"nearestDoor", e.nearestDoorId},
            {"distanceM", e.travelDistanceM},
            {"maxAllowedM", e.maxAllowedM},
            {"pass", e.pass},
        });
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string ColumnFootingRecommendations(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& r : BimEngineeringTools::CheckColumnFootingLoads(doc)) {
        arr.push_back({
            {"footing", r.footingGlobalId},
            {"loadKN", r.factoredLoadKN},
            {"bearingKPa", r.bearingPressureKPa},
            {"recommendedSideM", r.recommendedSideM},
            {"pass", r.bearingPass},
        });
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string PipeSizingCheck(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto p = BimEngineeringTools::ComputePipeSizing(doc);
    json out = {
        {"occupantLoad", p.occupantLoad},
        {"wsfu", p.wsfuEstimate},
        {"dfu", p.dfuEstimate},
        {"peakGpm", p.peakGpm},
        {"supplyDiaMm", p.recommendedSupplyDiaMm},
        {"drainDiaMm", p.recommendedDrainDiaMm},
    };
    return MakeToolResult(call.id, out.dump(2)).dump();
}

std::string DaylightWfrCheck(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& d : BimEngineeringTools::CheckDaylightWfr(doc)) {
        arr.push_back({
            {"level", d.levelGlobalId},
            {"floorAreaM2", d.floorAreaM2},
            {"glazingAreaM2", d.glazingAreaM2},
            {"wfrPct", d.wfrPct},
            {"pass", d.pass},
        });
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string CheckAdaAndStairs(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto ada = BimCodeCompliance::CheckAdaCompliance(doc);
    const auto st = BimCodeCompliance::CheckStairCodeIbc(doc);
    json out = {{"adaChecks", ada.size()}, {"stairChecks", st.size()}};
    return MakeToolResult(call.id, out.dump(2)).dump();
}

std::string ConcretePourEstimate(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& r : BimCodeCompliance::ComputeConcretePourByLevel(doc)) {
        arr.push_back({{"level", r.levelName}, {"m3", r.volumeM3}, {"yd3", r.volumeYd3}, {"trucks10Yd3", r.truckloads10Yd3}});
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string SteelTonnage(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& r : BimCodeCompliance::ComputeSteelTonnage(doc)) {
        arr.push_back({{"level", r.levelName}, {"members", r.memberCount}, {"metricTons", r.metricTons}});
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string CheckBeamShear(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto res = BimBuildingSystems::CheckBeamShear(doc);
    json arr = json::array();
    for (const auto& r : res) arr.push_back({{"id", r.globalId}, {"vuKN", r.shearForceKN}, {"capKN", r.shearCapacityKN}, {"pass", r.pass}});
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string CheckPunchingShear(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto res = BimBuildingSystems::CheckPunchingShear(doc);
    json arr = json::array();
    for (const auto& r : res) arr.push_back({{"col", r.columnGlobalId}, {"vuKN", r.punchingLoadKN}, {"capKN", r.capacityKN}, {"pass", r.pass}});
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string EstimateSprinklers(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto s = BimBuildingSystems::EstimateSprinklersNfpa13(doc);
    return MakeToolResult(call.id, json{{"floorAreaM2", s.totalFloorAreaM2}, {"heads", s.headCount}}.dump(2)).dump();
}

std::string EstimateElectricalKva(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto e = BimBuildingSystems::EstimateElectricalAndLpd(doc);
    return MakeToolResult(call.id, json{{"totalKva", e.totalKva}, {"lpdWPerM2", e.lpdWPerM2}, {"circuits", e.recommendedPanelCircuits}, {"pass", e.lpdAshraePass}}.dump(2)).dump();
}

std::string CheckThermalUa(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto t = BimBuildingSystems::EstimateThermalPvAndLcc(doc);
    return MakeToolResult(call.id, json{{"uaWPerK", t.totalUaWPerK}, {"euiKwhM2Yr", t.estimatedEuiKwhPerM2Yr}, {"pvKwp", t.rooftopPvKwp}, {"npv30YrUsd", t.lifecycle30YrNpvUsd}}.dump(2)).dump();
}

std::string CheckStoryDrift(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto r = BimEngineeringAdvanced::CheckStoryDrift(doc);
    return MakeToolResult(call.id, json{{"driftMm", r.lateralDriftMm}, {"allowableMm", r.allowableDriftMm}, {"pass", r.pass}}.dump(2)).dump();
}

std::string CheckFootingEccentricity(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& r : BimEngineeringAdvanced::CheckFootingEccentricity(doc)) {
        arr.push_back({{"id", r.footingGlobalId}, {"e", r.eccentricityM}, {"kern", r.kernLimitM}, {"pass", r.pass}});
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string CheckVentilation621(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& v : BimEngineeringAdvanced::CheckVentilationAshrae621(doc)) {
        arr.push_back({{"space", v.spaceGlobalId}, {"occ", v.occupants}, {"cfm", v.requiredOutdoorCfm}});
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string EstimatePlumbingFixtures(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto p = BimEngineeringAdvanced::EstimatePlumbingFixturesIpc(doc);
    return MakeToolResult(call.id, json{{"occupants", p.totalOccupants}, {"wc", p.waterClosets}, {"lav", p.lavatories}, {"ada", p.adaStalls}}.dump(2)).dump();
}

std::string CheckSnowLoad(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto s = BimEngineeringAdvanced::ComputeSnowLoadAsce7(doc);
    return MakeToolResult(call.id, json{{"flatSnowKPa", s.flatRoofSnowKPa}, {"totalSnowKN", s.totalRoofSnowKN}}.dump(2)).dump();
}

std::string CheckFloorVibration(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto f = BimEngineeringAdvanced::CheckFloorVibration(doc);
    return MakeToolResult(call.id, json{{"freqHz", f.fundamentalFreqHz}, {"minHz", f.minComfortHz}, {"pass", f.pass}}.dump(2)).dump();
}

std::string CheckIeccEnvelope(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto r = BimEngineeringAdvanced::CheckIeccEnvelope(doc);
    return MakeToolResult(call.id, json{{"zone", r.climateZone}, {"wwrPct", r.avgWwrPct}, {"roofR", r.roofRValue}, {"pass", r.pass}}.dump(2)).dump();
}

std::string LeedPrecheck(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto l = BimEngineeringAdvanced::ComputeLeedPrecheck(doc);
    return MakeToolResult(call.id, json{{"credits", l.estimatedCredits}, {"tier", l.projectedTier}, {"cisternL", l.rainwaterCisternL}}.dump(2)).dump();
}

std::string MaterialCarbonTakeoff(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& r : BimConstraints::ComputeMaterialCarbonTakeoff(doc)) {
        arr.push_back({
            {"material", r.materialName},
            {"volumeM3", r.volumeM3},
            {"massKg", r.estimatedMassKg},
            {"embodiedCarbonKgCO2e", r.embodiedCarbonKgCO2e},
        });
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string SolarStudy(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto sp = SolarStudyAnalyzer::ComputeSolarPosition(
        call.args.value("latitude_deg", 40.7), call.args.value("day_of_year", 172), call.args.value("solar_hour", 9.0));
    const auto shadows = SolarStudyAnalyzer::ComputeDocumentShadows(doc, sp, 0.0);
    double area = 0.0;
    for (const auto& s : shadows) area += s.areaM2;
    json out = {{"altitudeDeg", sp.altitudeDeg}, {"azimuthDeg", sp.azimuthDeg},
                {"isDaylight", sp.isDaylight}, {"shadedAreaM2", area}};
    return MakeToolResult(call.id, out.dump(2)).dump();
}

std::string RebarSummary(const ToolCall& call) {
    const Aabb3 col{{0.0, 0.0, 0.0}, {0.40, 0.40, 3.60}};
    const auto cage = StructuralDetailer::BuildColumnRebarCage("REB_COL_1", col);
    const auto conn = StructuralDetailer::BuildBoltedGussetConnection("CONN_1", {2.0, 0.0, 3.2});
    json out = {{"rebarBars", cage.longitudinalBarCount}, {"stirrups", cage.stirrupCount},
                {"rebarWeightKg", cage.estimatedWeightKg}, {"bolts", conn.boltCount},
                {"shearCapKn", conn.estimatedShearCapacityKn}};
    return MakeToolResult(call.id, out.dump(2)).dump();
}

} // namespace

const ToolTable& CheckingTools() {
    static const ToolTable tools{
        {"bim_column_load_takedown", &ColumnLoadTakedown},
        {"bim_lateral_load_check", &LateralLoadCheck},
        {"bim_column_axial_check", &ColumnAxialCheck},
        {"bim_egress_check", &EgressCheck},
        {"bim_column_footing_recommendations", &ColumnFootingRecommendations},
        {"bim_pipe_sizing_check", &PipeSizingCheck},
        {"bim_daylight_wfr_check", &DaylightWfrCheck},
        {"bim_check_ada_and_stairs", &CheckAdaAndStairs},
        {"bim_concrete_pour_estimate", &ConcretePourEstimate},
        {"bim_steel_tonnage", &SteelTonnage},
        {"bim_check_beam_shear", &CheckBeamShear},
        {"bim_check_punching_shear", &CheckPunchingShear},
        {"bim_estimate_sprinklers", &EstimateSprinklers},
        {"bim_estimate_electrical_kva", &EstimateElectricalKva},
        {"bim_check_thermal_ua", &CheckThermalUa},
        {"bim_check_story_drift", &CheckStoryDrift},
        {"bim_check_footing_eccentricity", &CheckFootingEccentricity},
        {"bim_check_ventilation_62_1", &CheckVentilation621},
        {"bim_estimate_plumbing_fixtures", &EstimatePlumbingFixtures},
        {"bim_check_snow_load", &CheckSnowLoad},
        {"bim_check_floor_vibration", &CheckFloorVibration},
        {"bim_check_iecc_envelope", &CheckIeccEnvelope},
        {"bim_leed_precheck", &LeedPrecheck},
        {"bim_material_carbon_takeoff", &MaterialCarbonTakeoff},
        {"bim_solar_study", &SolarStudy},
        {"bim_rebar_summary", &RebarSummary},
    };
    return tools;
}

} // namespace spark3d::bim::mcp
