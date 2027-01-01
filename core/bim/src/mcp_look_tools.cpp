#include "mcp_tools.hpp"
#include "spark3d/bim/content_catalog.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/mesh_reports.hpp"
#include "spark3d/bim/model_audit.hpp"
#include "spark3d/bim/project_report.hpp"
#include "spark3d/bim/spatial_index.hpp"
#include "spark3d/bim/worksets.hpp"

#include <algorithm>
#include <cstddef>
#include <string>

// Tools that tell what is in the building.
namespace spark3d::bim::mcp {

namespace {

std::string Summary(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto sum = BimProjectReport::ComputeSummary(doc);
    const auto env = BimEngineeringTools::ComputeEnvelopeMetrics(doc);
    json out = {
        {"project", doc.ProjectName()},
        {"levels", sum.levelCount},
        {"familyTypes", sum.familyTypeCount},
        {"elements", sum.elementCount},
        {"grossFloorAreaM2", sum.grossFloorAreaM2},
        {"totalOccupants", sum.totalOccupants},
        {"totalVolumeM3", sum.totalVolumeM3},
        {"totalEstimatedCostUSD", sum.totalEstimatedCost},
        {"clashes", sum.clashCount},
        {"auditErrors", sum.auditErrorCount},
        {"auditWarnings", sum.auditWarningCount},
        {"windowToWallRatioPct", env.windowToWallRatioPct},
        {"slabDeadLoadKN", env.slabDeadLoadKN},
        {"estCoolingLoadBtuHr", env.estCoolingLoadBtuHr},
    };
    return MakeToolResult(call.id, out.dump(2)).dump();
}

std::string SearchElements(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const std::string q = call.args.value("query", "");
    json arr = json::array();
    for (const auto& el : BimProjectReport::SearchElements(doc, q)) {
        arr.push_back({
            {"globalId", el.globalId},
            {"name", el.name},
            {"entity", ToIfcEntityName(el.type)},
            {"material", el.materialName},
            {"phase", ToPhaseLabel(el.phase)},
            {"levelId", el.levelGlobalId},
        });
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string DetectMepFittings(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& f : BimEngineeringTools::DetectMepFittings(doc)) {
        arr.push_back({
            {"elementA", f.elementAGlobalId},
            {"elementB", f.elementBGlobalId},
            {"fittingType", f.fittingType},
        });
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string ListWorksets(const ToolCall& call) {
    BimWorksetManager wm;
    json arr = json::array();
    for (const auto& ws : wm.Worksets()) {
        arr.push_back({{"id", ws.id}, {"name", ws.name}, {"visible", ws.visible}, {"owner", ws.owner}});
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string ValidateIfc4(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto step = doc.SerializeIfc4();
    if (!step.ok) return MakeToolResult(call.id, step.error, true).dump();
    const auto val = IfcDocument::ValidateIfc4Text(step.value);
    if (!val.ok) return MakeToolResult(call.id, val.error, true).dump();
    return MakeToolResult(call.id, "IFC4 VALID: " + std::to_string(val.value) + " STEP entities.").dump();
}

std::string ComputeModelFingerprint(const ToolCall& call) {
    const auto& doc = call.session.Document();
    return MakeToolResult(call.id, BimMeshReports::ComputeModelFingerprintHex(doc)).dump();
}

std::string DetectClashes(const ToolCall& call) {
    const auto& doc = call.session.Document();
    json arr = json::array();
    for (const auto& c : doc.DetectClashes(true, 0.0)) {
        arr.push_back({
            {"id", c.id},
            {"elementA", c.elementAGlobalId},
            {"elementB", c.elementBGlobalId},
            {"depthMeters", c.penetrationDepthMeters},
            {"description", c.description},
        });
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string AuditModel(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const auto report = BimModelAudit::RunAudit(doc);
    return MakeToolResult(call.id, BimModelAudit::FormatReportText(report)).dump();
}

std::string CatalogList(const ToolCall& call) {
    json arr = json::array();
    for (const auto& f : BuiltInFamilyCatalog::AllFamilies()) {
        arr.push_back({{"id", f.familyId}, {"name", f.familyName}});
    }
    return MakeToolResult(call.id, arr.dump(2)).dump();
}

std::string ScaleBench(const ToolCall& call) {
    const auto n = static_cast<std::size_t>(std::max(100, call.args.value("element_count", 10000)));
    const auto b = BimSpatialIndex::RunScaleBenchmark(n);
    json out = {{"n", b.elementCount}, {"buildMs", b.bvhBuildMs},
                {"aabbMs", b.aabbQueryMs}, {"ray1000Ms", b.raycast1000Ms}, {"clashMs", b.broadphaseClashMs}};
    return MakeToolResult(call.id, out.dump(2)).dump();
}

} // namespace

const ToolTable& LookingTools() {
    static const ToolTable tools{
        {"bim_summary", &Summary},
        {"bim_search_elements", &SearchElements},
        {"bim_detect_mep_fittings", &DetectMepFittings},
        {"bim_list_worksets", &ListWorksets},
        {"bim_validate_ifc4", &ValidateIfc4},
        {"bim_compute_model_fingerprint", &ComputeModelFingerprint},
        {"bim_detect_clashes", &DetectClashes},
        {"bim_audit_model", &AuditModel},
        {"bim_catalog_list", &CatalogList},
        {"bim_scale_bench", &ScaleBench},
    };
    return tools;
}

} // namespace spark3d::bim::mcp
