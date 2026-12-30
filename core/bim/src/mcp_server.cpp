#include "spark3d/bim/mcp_server.hpp"

#include "spark3d/bim/analysis_adapters.hpp"
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/auto_classifier.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/building_systems.hpp"
#include "spark3d/bim/code_compliance.hpp"
#include "spark3d/bim/content_catalog.hpp"
#include "spark3d/bim/dxf_exporter.hpp"
#include "spark3d/bim/engineering_advanced.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/export_formats.hpp"
#include "spark3d/bim/gltf_exporter.hpp"
#include "spark3d/bim/mep_routing.hpp"
#include "spark3d/bim/mesh_reports.hpp"
#include "spark3d/bim/model_audit.hpp"
#include "spark3d/bim/project_report.hpp"
#include "spark3d/bim/project_sidecar.hpp"
#include "spark3d/bim/sheet_composer.hpp"
#include "spark3d/bim/spatial_index.hpp"
#include "spark3d/bim/structural_detailing.hpp"
#include "spark3d/bim/visualization.hpp"
#include "spark3d/bim/worksets.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <nlohmann/json.hpp>

#include <istream>
#include <ostream>
#include <string>

namespace spark3d::bim {

namespace {

using json = nlohmann::json;

json MakeError(const json& id, int code, const std::string& message) {
    return {{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
}

json MakeToolResult(const json& id, const std::string& text, bool isError = false) {
    return {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", {
            {"content", json::array({{{"type", "text"}, {"text", text}}})},
            {"isError", isError},
        }},
    };
}

json ToolDef(const std::string& name, const std::string& desc, json props, json required = json::array()) {
    return {
        {"name", name},
        {"description", desc},
        {"inputSchema", {
            {"type", "object"},
            {"properties", std::move(props)},
            {"required", std::move(required)},
        }},
    };
}

} // namespace

BimMcpServer::BimMcpServer(BimViewerSession session)
    : session_(std::move(session)) {}

std::string BimMcpServer::HandleJsonLine(const std::string& jsonLine) {
    if (jsonLine.empty()) return {};

    json req;
    try {
        req = json::parse(jsonLine);
    } catch (const std::exception& e) {
        return MakeError(nullptr, -32700, std::string("Parse error: ") + e.what()).dump();
    }

    if (!req.is_object() || !req.contains("method") || !req["method"].is_string()) {
        return MakeError(req.contains("id") ? req["id"] : json(nullptr), -32600, "Invalid JSON-RPC request.").dump();
    }

    // Notifications (no "id") produce no response
    if (!req.contains("id")) {
        return {};
    }

    const json id = req["id"];
    const std::string method = req["method"].get<std::string>();
    const json params = req.contains("params") && req["params"].is_object() ? req["params"] : json::object();

    if (method == "initialize") {
        json resp = {
            {"jsonrpc", "2.0"},
            {"id", id},
            {"result", {
                {"protocolVersion", "2024-11-05"},
                {"capabilities", {{"tools", json::object()}}},
                {"serverInfo", {{"name", "spark3d-bim-mcp"}, {"version", "0.1.0"}}},
            }},
        };
        return resp.dump();
    }

    if (method == "prompts/list") {
        json prompts = json::array({
            {{"name", "clash_review"}, {"description", "Review active cross-discipline clashes and propose routing fixes."}},
            {{"name", "code_audit"}, {"description", "Run ADA, IBC stair, egress, fire-rating, and energy compliance audit."}},
            {{"name", "structural_review"}, {"description", "Run beam, column axial, punching shear, drift, and snow load checks."}},
            {{"name", "sustainability_review"}, {"description", "Run IECC envelope, carbon takeoff, PV, and LEED pre-check."}},
            {{"name", "mep_coordination_review"}, {"description", "Review HVAC duct sizing, fan power, fittings, and clash routing."}},
            {{"name", "cost_value_engineering"}, {"description", "Analyze QTO cost breakdown, concrete truckloads, and steel tonnage."}},
        });
        return json{{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"prompts", prompts}}}}.dump();
    }

    if (method == "prompts/get") {
        const std::string pname = params.value("name", "clash_review");
        const std::string msg = (pname == "code_audit")
            ? "Run bim_check_ada_and_stairs, bim_egress_check, bim_check_thermal_ua, and summarize pass/fail items."
            : "Call bim_detect_clashes, inspect each clash, and suggest bim_route_around_clash or bim_autofix_clash.";
        return json{{"jsonrpc", "2.0"}, {"id", id}, {"result", {
            {"description", pname},
            {"messages", json::array({{{"role", "user"}, {"content", {{"type", "text"}, {"text", msg}}}}})}
        }}}.dump();
    }

    if (method == "resources/list") {
        json resources = json::array({
            {{"uri", "bim://summary"}, {"name", "Project Summary"}, {"mimeType", "application/json"}},
            {{"uri", "bim://clashes"}, {"name", "Active Clashes"}, {"mimeType", "application/json"}},
            {{"uri", "bim://sheets/G001"}, {"name", "Cover Sheet G001 SVG"}, {"mimeType", "image/svg+xml"}},
            {{"uri", "bim://schedules/qto"}, {"name", "QTO Schedule CSV"}, {"mimeType", "text/csv"}},
            {{"uri", "bim://schedules/doors"}, {"name", "Door/Window Schedule CSV"}, {"mimeType", "text/csv"}},
            {{"uri", "bim://compliance"}, {"name", "Compliance Sheet P201 SVG"}, {"mimeType", "image/svg+xml"}},
            {{"uri", "bim://schedules/carbon"}, {"name", "Embodied Carbon CSV"}, {"mimeType", "text/csv"}},
            {{"uri", "bim://sheets/P201"}, {"name", "Compliance Sheet P201 SVG"}, {"mimeType", "image/svg+xml"}},
        });
        return json{{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"resources", resources}}}}.dump();
    }

    if (method == "resources/read") {
        const std::string uri = params.value("uri", "");
        const auto& doc = session_.Document();
        std::string text;
        std::string mime = "application/json";
        if (uri == "bim://summary") {
            const auto sum = BimProjectReport::ComputeSummary(doc);
            text = json{{"project", doc.ProjectName()}, {"elements", sum.elementCount}, {"clashes", sum.clashCount}, {"costUSD", sum.totalEstimatedCost}}.dump(2);
        } else if (uri == "bim://clashes") {
            json arr = json::array();
            for (const auto& c : doc.DetectClashes(true, 0.0)) arr.push_back({{"id", c.id}, {"desc", c.description}});
            text = arr.dump(2);
        } else if (uri == "bim://sheets/G001") {
            mime = "image/svg+xml";
            const auto g = SheetComposer::ComposeCoverSheetSvg(doc);
            text = g.ok ? g.value : "";
        } else if (uri == "bim://schedules/qto") {
            mime = "text/csv";
            text = BimEngineeringTools::ExportQtoScheduleCsv(doc);
        } else if (uri == "bim://schedules/doors") {
            mime = "text/csv";
            text = BimEngineeringTools::ExportDoorWindowScheduleCsv(doc);
        } else if (uri == "bim://compliance" || uri == "bim://sheets/P201") {
            mime = "image/svg+xml";
            const auto p = SheetComposer::ComposeComplianceSheetSvg(doc);
            text = p.ok ? p.value : "";
        } else if (uri == "bim://schedules/carbon") {
            mime = "text/csv";
            text = BimConstraints::ExportMaterialCarbonCsv(doc);
        } else {
            return MakeError(id, -32002, "Unknown resource URI: " + uri).dump();
        }
        return json{{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"contents", json::array({{{"uri", uri}, {"mimeType", mime}, {"text", text}}})}}}}.dump();
    }

    if (method == "tools/list") {
        json tools = json::array({
            ToolDef("bim_summary", "Returns project KPIs (levels, types, elements, GFA, occupants, cost, clashes, audit counts, WWR, cooling BTU/hr).", json::object()),
            ToolDef("bim_search_elements", "Case-insensitive search across elements by ID, name, material, IFC entity, type, or phase.",
                    {{"query", {{"type", "string"}}}}),
            ToolDef("bim_detect_clashes", "Detects cross-discipline clashes in the active BIM model.", json::object()),
            ToolDef("bim_autofix_clash", "Automatically resolves a clash by offsetting the MEP element below the obstructing element.",
                    {{"clash_id", {{"type", "string"}}}}, json::array({"clash_id"})),
            ToolDef("bim_audit_model", "Runs the Revit-style Model Audit health check.", json::object()),
            ToolDef("bim_bimify", "BricsCAD-style auto-classifier inferring IFC types, disciplines, and levels.",
                    {{"only_generic", {{"type", "boolean"}}}}),
            ToolDef("bim_catalog_list", "Lists the 50 built-in parametric families.", json::object()),
            ToolDef("bim_route_mep", "Routes an orthogonal obstacle-avoiding duct or pipe with 90-deg elbows.",
                    {{"prefix", {{"type", "string"}}}, {"level_id", {{"type", "string"}}},
                     {"x0", {{"type", "number"}}}, {"y0", {{"type", "number"}}}, {"z0", {{"type", "number"}}},
                     {"x1", {{"type", "number"}}}, {"y1", {{"type", "number"}}}, {"z1", {{"type", "number"}}}}),
            ToolDef("bim_solar_study", "Computes solar altitude, azimuth, and total ground shadow area (m2).",
                    {{"latitude_deg", {{"type", "number"}}}, {"day_of_year", {{"type", "integer"}}}, {"solar_hour", {{"type", "number"}}}}),
            ToolDef("bim_rebar_summary", "Computes sample column rebar cage weight and bolted gusset shear capacity.", json::object()),
            ToolDef("bim_scale_bench", "Runs the BVH spatial index stress benchmark.",
                    {{"element_count", {{"type", "integer"}}}}),
            ToolDef("bim_add_wall", "Authors a new parametric wall on the specified level.",
                    {{"id", {{"type", "string"}}}, {"name", {{"type", "string"}}}, {"level_id", {{"type", "string"}}},
                     {"x0", {{"type", "number"}}}, {"y0", {{"type", "number"}}},
                     {"x1", {{"type", "number"}}}, {"y1", {{"type", "number"}}}},
                    json::array({"id", "level_id", "x0", "y0", "x1", "y1"})),
            ToolDef("bim_add_column", "Authors a structural steel column spanning between base and top levels.",
                    {{"id", {{"type", "string"}}}, {"base_level", {{"type", "string"}}}, {"top_level", {{"type", "string"}}},
                     {"x", {{"type", "number"}}}, {"y", {{"type", "number"}}}},
                    json::array({"id", "base_level", "top_level", "x", "y"})),
            ToolDef("bim_add_beam", "Authors a structural beam on the specified level.",
                    {{"id", {{"type", "string"}}}, {"level_id", {{"type", "string"}}},
                     {"x0", {{"type", "number"}}}, {"y0", {{"type", "number"}}},
                     {"x1", {{"type", "number"}}}, {"y1", {{"type", "number"}}}},
                    json::array({"id", "level_id", "x0", "y0", "x1", "y1"})),
            ToolDef("bim_add_stair", "Authors a stepped monolithic stair run between two levels.",
                    {{"id", {{"type", "string"}}}, {"base_level", {{"type", "string"}}}, {"top_level", {{"type", "string"}}},
                     {"min_x", {{"type", "number"}}}, {"min_y", {{"type", "number"}}}, {"steps", {{"type", "integer"}}}},
                    json::array({"id", "base_level", "top_level", "min_x", "min_y"})),
            ToolDef("bim_undo", "Undoes the most recent mutating BIM operation.", json::object()),
            ToolDef("bim_export_ifc", "Exports the current BIM model to an ISO-10303-21 IFC4 STEP file.",
                    {{"output_path", {{"type", "string"}}}}, json::array({"output_path"})),
            ToolDef("bim_adjust_level", "Moves a level elevation and cascades shifts/stretches to constrained elements.",
                    {{"level_id", {{"type", "string"}}}, {"new_elevation_m", {{"type", "number"}}}},
                    json::array({"level_id", "new_elevation_m"})),
            ToolDef("bim_array_linear", "Creates evenly spaced linear copies of an element.",
                    {{"element_id", {{"type", "string"}}}, {"count", {{"type", "integer"}}},
                     {"dx", {{"type", "number"}}}, {"dy", {{"type", "number"}}}, {"dz", {{"type", "number"}}}},
                    json::array({"element_id", "count"})),
            ToolDef("bim_mirror_element", "Mirrors an element across X or Y plane.",
                    {{"element_id", {{"type", "string"}}}, {"axis", {{"type", "string"}}}, {"plane_coord", {{"type", "number"}}}},
                    json::array({"element_id"})),
            ToolDef("bim_material_carbon_takeoff", "Computes material mass (kg) and embodied carbon (kgCO2e) takeoff.", json::object()),
            ToolDef("bim_column_load_takedown", "Computes tributary column loads (kN) and footing soil bearing checks (kPa).", json::object()),
            ToolDef("bim_detect_mep_fittings", "Detects MEP Elbow 90 and inline reducer junctions.", json::object()),
            ToolDef("bim_route_around_clash", "Auto-routes a clashing duct/pipe underneath the obstructing element with vertical jogs.",
                    {{"clash_id", {{"type", "string"}}}}, json::array({"clash_id"})),
            ToolDef("bim_list_worksets", "Lists active Revit-style worksets and ownership status.", json::object()),
            ToolDef("bim_align_elements", "Aligns a moving element face/center to a target element (Revit AL).",
                    {{"moving_id", {{"type", "string"}}}, {"target_id", {{"type", "string"}}},
                     {"face", {{"type", "string"}}}},
                    json::array({"moving_id", "target_id", "face"})),
            ToolDef("bim_export_dxf", "Exports a 2D floor plan as ASCII DXF R12.",
                    {{"level_id", {{"type", "string"}}}, {"output_path", {{"type", "string"}}}},
                    json::array({"level_id", "output_path"})),
            ToolDef("bim_export_bcf_xml", "Exports active cross-discipline clashes as BCF 2.1 XML.",
                    {{"output_path", {{"type", "string"}}}}, json::array({"output_path"})),
            ToolDef("bim_save_project", "Saves the persistent .sparkbim.json project sidecar.",
                    {{"output_path", {{"type", "string"}}}}, json::array({"output_path"})),
            ToolDef("bim_lateral_load_check", "Computes ASCE 7 equivalent lateral wind and seismic base shear estimate.", json::object()),
            ToolDef("bim_move_element", "Translates an element by (dx, dy, dz) meters.",
                    {{"element_id", {{"type", "string"}}}, {"dx", {{"type", "number"}}},
                     {"dy", {{"type", "number"}}}, {"dz", {{"type", "number"}}}},
                    json::array({"element_id"})),
            ToolDef("bim_add_mep_fixture", "Places a single MEP fixture (Diffuser, Luminaire, Sprinkler).",
                    {{"id", {{"type", "string"}}}, {"level_id", {{"type", "string"}}},
                     {"fixture_kind", {{"type", "string"}}}, {"x", {{"type", "number"}}},
                     {"y", {{"type", "number"}}}, {"z", {{"type", "number"}}}},
                    json::array({"id", "level_id", "x", "y", "z"})),
            ToolDef("bim_array_room_fixtures", "Auto-arrays ceiling fixtures across an IfcSpace room.",
                    {{"space_id", {{"type", "string"}}}, {"fixture_kind", {{"type", "string"}}},
                     {"spacing_x", {{"type", "number"}}}, {"spacing_y", {{"type", "number"}}}},
                    json::array({"space_id"})),
            ToolDef("bim_column_axial_check", "Runs Euler/AISC axial compression & buckling check on all columns.", json::object()),
            ToolDef("bim_egress_check", "Estimates straight-line egress travel distance from every space to nearest door.", json::object()),
            ToolDef("bim_column_footing_recommendations", "Recommends square footing size (m) for each column/footing load takedown.", json::object()),
            ToolDef("bim_pipe_sizing_check", "Estimates IPC-style WSFU/DFU and main water/drain pipe diameters (mm).", json::object()),
            ToolDef("bim_daylight_wfr_check", "Checks IBC 1205.2 window-to-floor natural light ratio (WFR >= 8%) per level.", json::object()),
            ToolDef("bim_export_cover_sheet_svg", "Exports the G001 Cover Sheet & Sheet Index SVG.",
                    {{"output_path", {{"type", "string"}}}}, json::array({"output_path"})),
            ToolDef("bim_generate_bay_grid", "Generates a structural column/beam/footing bay grid.",
                    {{"bays_x", {{"type", "integer"}}}, {"bays_y", {{"type", "integer"}}},
                     {"span_x", {{"type", "number"}}}, {"span_y", {{"type", "number"}}}, {"stories", {{"type", "integer"}}}}),
            ToolDef("bim_offset_wall", "Duplicates a wall parallel by offset_m meters.",
                    {{"wall_id", {{"type", "string"}}}, {"new_id", {{"type", "string"}}}, {"offset_m", {{"type", "number"}}}},
                    json::array({"wall_id", "new_id", "offset_m"})),
            ToolDef("bim_add_ramp", "Authors a sloped ramp with ADA slope tracking.",
                    {{"id", {{"type", "string"}}}, {"level_id", {{"type", "string"}}},
                     {"length_m", {{"type", "number"}}}, {"width_m", {{"type", "number"}}}, {"rise_m", {{"type", "number"}}}},
                    json::array({"id", "level_id"})),
            ToolDef("bim_check_ada_and_stairs", "Checks ADA door/ramp rules and IBC 7-11 stair riser/tread limits.", json::object()),
            ToolDef("bim_concrete_pour_estimate", "Computes concrete pour volume (m3, yd3, 10-yd3 truckloads) per level.", json::object()),
            ToolDef("bim_steel_tonnage", "Computes structural steel weight and tonnage per level.", json::object()),
            ToolDef("bim_export_gltf", "Exports the 3D BIM scene as a self-contained ASCII glTF 2.0 file.",
                    {{"output_path", {{"type", "string"}}}}, json::array({"output_path"})),
            ToolDef("bim_check_beam_shear", "Runs beam shear quick check across structural beams.", json::object()),
            ToolDef("bim_check_punching_shear", "Runs ACI flat-slab punching shear estimate around columns.", json::object()),
            ToolDef("bim_estimate_sprinklers", "Estimates NFPA 13 light-hazard sprinkler head count.", json::object()),
            ToolDef("bim_estimate_electrical_kva", "Estimates commercial electrical kVA, circuits, and ASHRAE LPD.", json::object()),
            ToolDef("bim_check_thermal_ua", "Computes envelope UA, EUI, rooftop PV, and 30-year NPV.", json::object()),
            ToolDef("bim_export_cobie_csv", "Exports COBie-style Space & Component CSVs.",
                    {{"output_dir", {{"type", "string"}}}}, json::array({"output_dir"})),
            ToolDef("bim_export_stl", "Exports the 3D massing scene as a binary STL file.",
                    {{"output_path", {{"type", "string"}}}}, json::array({"output_path"})),
            ToolDef("bim_export_geojson", "Exports building footprint polygons as GeoJSON.",
                    {{"output_path", {{"type", "string"}}}}, json::array({"output_path"})),
            ToolDef("bim_validate_ifc4", "Validates IFC4 STEP syntax and counts entity records.", json::object()),
            ToolDef("bim_check_story_drift", "Checks lateral story drift (mm) vs h/400 limit.", json::object()),
            ToolDef("bim_check_footing_eccentricity", "Checks footing kern eccentricity (e <= B/6).", json::object()),
            ToolDef("bim_check_ventilation_62_1", "Computes ASHRAE 62.1 outdoor-air CFM per room.", json::object()),
            ToolDef("bim_estimate_plumbing_fixtures", "Estimates IPC plumbing fixtures & ADA stalls from occupancy.", json::object()),
            ToolDef("bim_check_snow_load", "Estimates ASCE 7 flat-roof snow load.", json::object()),
            ToolDef("bim_check_floor_vibration", "Checks fundamental footfall vibration frequency (Hz).", json::object()),
            ToolDef("bim_check_iecc_envelope", "Checks IECC climate-zone roof R-value and WWR compliance.", json::object()),
            ToolDef("bim_leed_precheck", "Computes LEED v4.1 pre-check score, tier, and rainwater cistern size.", json::object()),
            ToolDef("bim_purge_unused_types", "Reports unused FamilyTypes in the active model.", json::object()),
            ToolDef("bim_compute_model_fingerprint", "Computes deterministic 64-bit FNV-1a model fingerprint.", json::object()),
            ToolDef("bim_export_markdown_report", "Exports a Markdown coordination report.",
                    {{"output_path", {{"type", "string"}}}}, json::array({"output_path"})),
            ToolDef("bim_export_jsonl", "Exports elements as JSON Lines (.jsonl).",
                    {{"output_path", {{"type", "string"}}}}, json::array({"output_path"})),
            ToolDef("bim_export_ascii_stl", "Exports 3D scene as ASCII STL.",
                    {{"output_path", {{"type", "string"}}}}, json::array({"output_path"})),
            ToolDef("bim_add_x_brace", "Adds diagonal steel X-bracing between two XY points.",
                    {{"id_prefix", {{"type", "string"}}}, {"level_id", {{"type", "string"}}}}),
            ToolDef("bim_seed_catalog", "Seeds AISC steel & concrete FamilyType presets into the active project.", json::object()),
            ToolDef("bim_export_sheet_svg", "Exports a composed drawing sheet (A101, A201, A301, S101, M101) to an SVG file.",
                    {{"sheet", {{"type", "string"}}}, {"output_path", {{"type", "string"}}}},
                    json::array({"sheet", "output_path"})),
            ToolDef("bim_export_html_report", "Exports a standalone HTML coordination report with embedded SVG plan.",
                    {{"output_path", {{"type", "string"}}}}, json::array({"output_path"})),
        });
        return json{{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"tools", tools}}}}.dump();
    }

    if (method == "tools/call") {
        const std::string tool = params.value("name", "");
        const json args = params.contains("arguments") && params["arguments"].is_object()
                              ? params["arguments"]
                              : json::object();
        const auto& doc = session_.Document();

        if (tool == "bim_summary") {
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
            return MakeToolResult(id, out.dump(2)).dump();
        }
        if (tool == "bim_search_elements") {
            const std::string q = args.value("query", "");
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
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_column_load_takedown") {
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
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_detect_mep_fittings") {
            json arr = json::array();
            for (const auto& f : BimEngineeringTools::DetectMepFittings(doc)) {
                arr.push_back({
                    {"elementA", f.elementAGlobalId},
                    {"elementB", f.elementBGlobalId},
                    {"fittingType", f.fittingType},
                });
            }
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_route_around_clash") {
            const std::string cid = args.value("clash_id", "");
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::RouteAroundClash(session_.Document(), cid, 0.08);
            if (!res.ok) { (void)session_.Undo(); return MakeToolResult(id, res.error, true).dump(); }
            return MakeToolResult(id, "Re-routed clash " + cid + " into " + std::to_string(res.value.size()) + " segments.").dump();
        }
        if (tool == "bim_list_worksets") {
            BimWorksetManager wm;
            json arr = json::array();
            for (const auto& ws : wm.Worksets()) {
                arr.push_back({{"id", ws.id}, {"name", ws.name}, {"visible", ws.visible}, {"owner", ws.owner}});
            }
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_align_elements") {
            const std::string mv = args.value("moving_id", "");
            const std::string tg = args.value("target_id", "");
            const std::string fc = args.value("face", "MinX");
            AlignFace face = AlignFace::MinX;
            if (fc == "MaxX") face = AlignFace::MaxX;
            else if (fc == "MinY") face = AlignFace::MinY;
            else if (fc == "MaxY") face = AlignFace::MaxY;
            else if (fc == "MinZ") face = AlignFace::MinZ;
            else if (fc == "MaxZ") face = AlignFace::MaxZ;
            else if (fc == "CenterX") face = AlignFace::CenterX;
            else if (fc == "CenterY") face = AlignFace::CenterY;
            session_.PushUndoSnapshot();
            if (!BimConstraints::AlignElements(session_.Document(), mv, tg, face)) {
                (void)session_.Undo();
                return MakeToolResult(id, "Align failed for " + mv + " -> " + tg, true).dump();
            }
            return MakeToolResult(id, "Aligned " + mv + " to " + tg + " (" + fc + ")").dump();
        }
        if (tool == "bim_export_dxf") {
            const std::string lvl = args.value("level_id", "LVL_1");
            const std::string outPath = args.value("output_path", "plan.dxf");
            const auto dxf = DxfExporter::ExportFloorPlanDxf(doc, lvl);
            if (!dxf.ok) return MakeToolResult(id, dxf.error, true).dump();
            const auto wr = DxfExporter::WriteDxfFile(dxf.value, outPath);
            if (!wr.ok) return MakeToolResult(id, wr.error, true).dump();
            return MakeToolResult(id, "Exported DXF R12 to " + outPath).dump();
        }
        if (tool == "bim_export_bcf_xml") {
            const std::string outPath = args.value("output_path", "clashes.bcf.xml");
            const auto topics = doc.BuildBcfTopicsFromClashes(doc.DetectClashes(true, 0.0));
            const auto wr = IfcDocument::ExportBcf21Xml(topics, outPath);
            if (!wr.ok) return MakeToolResult(id, wr.error, true).dump();
            return MakeToolResult(id, "Exported " + std::to_string(topics.size()) + " BCF 2.1 topics to " + outPath).dump();
        }
        if (tool == "bim_save_project") {
            const std::string outPath = args.value("output_path", "project.sparkbim.json");
            BimWorksetManager wm;
            const auto sc = ProjectSidecarIO::Capture(doc, wm);
            const auto wr = ProjectSidecarIO::SaveToFile(sc, outPath);
            if (!wr.ok) return MakeToolResult(id, wr.error, true).dump();
            return MakeToolResult(id, "Saved project sidecar to " + outPath).dump();
        }
        if (tool == "bim_lateral_load_check") {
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
            return MakeToolResult(id, out.dump(2)).dump();
        }
        if (tool == "bim_move_element") {
            const std::string eid = args.value("element_id", "");
            auto el = session_.Document().FindElement(eid);
            if (!el) return MakeToolResult(id, "Element not found: " + eid, true).dump();
            const double dx = args.value("dx", 0.0);
            const double dy = args.value("dy", 0.0);
            const double dz = args.value("dz", 0.0);
            session_.PushUndoSnapshot();
            el->bounds.min.x += dx; el->bounds.max.x += dx;
            el->bounds.min.y += dy; el->bounds.max.y += dy;
            el->bounds.min.z += dz; el->bounds.max.z += dz;
            (void)session_.Document().UpdateElement(*el);
            return MakeToolResult(id, "Moved " + eid + " by (" + NumberText(dx) + ", " + NumberText(dy) + ", " + NumberText(dz) + ") m.").dump();
        }
        if (tool == "bim_add_mep_fixture") {
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::AddMepFixture(
                session_.Document(),
                args.value("id", "FIX_MCP"),
                args.value("fixture_kind", "Diffuser"),
                args.value("level_id", "LVL_1"),
                args.value("fixture_kind", "Diffuser"),
                {args.value("x", 3.0), args.value("y", 3.0), args.value("z", 2.8)});
            if (!res.ok) { (void)session_.Undo(); return MakeToolResult(id, res.error, true).dump(); }
            return MakeToolResult(id, "Placed MEP fixture " + res.value).dump();
        }
        if (tool == "bim_array_room_fixtures") {
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::AutoArrayRoomFixtures(
                session_.Document(),
                args.value("space_id", ""),
                args.value("fixture_kind", "Diffuser"),
                args.value("spacing_x", 3.0),
                args.value("spacing_y", 3.0));
            if (!res.ok) { (void)session_.Undo(); return MakeToolResult(id, res.error, true).dump(); }
            return MakeToolResult(id, "Arrayed " + std::to_string(res.value.size()) + " fixtures.").dump();
        }
        if (tool == "bim_column_axial_check") {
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
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_egress_check") {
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
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_column_footing_recommendations") {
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
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_pipe_sizing_check") {
            const auto p = BimEngineeringTools::ComputePipeSizing(doc);
            json out = {
                {"occupantLoad", p.occupantLoad},
                {"wsfu", p.wsfuEstimate},
                {"dfu", p.dfuEstimate},
                {"peakGpm", p.peakGpm},
                {"supplyDiaMm", p.recommendedSupplyDiaMm},
                {"drainDiaMm", p.recommendedDrainDiaMm},
            };
            return MakeToolResult(id, out.dump(2)).dump();
        }
        if (tool == "bim_daylight_wfr_check") {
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
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_export_cover_sheet_svg") {
            const std::string outPath = args.value("output_path", "sheet_g001.svg");
            const auto svg = SheetComposer::ComposeCoverSheetSvg(doc);
            if (!svg.ok) return MakeToolResult(id, svg.error, true).dump();
            const auto wr = SheetComposer::WriteSheetSvg(svg.value, outPath);
            if (!wr.ok) return MakeToolResult(id, wr.error, true).dump();
            return MakeToolResult(id, "Exported G001 Cover Sheet to " + outPath).dump();
        }
        if (tool == "bim_generate_bay_grid") {
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::GenerateBayGrid(
                session_.Document(), args.value("bays_x", 2), args.value("bays_y", 2),
                args.value("span_x", 6.0), args.value("span_y", 6.0), args.value("stories", 2));
            if (!res.ok) { (void)session_.Undo(); return MakeToolResult(id, res.error, true).dump(); }
            return MakeToolResult(id, "Generated bay grid with " + std::to_string(res.value) + " elements.").dump();
        }
        if (tool == "bim_offset_wall") {
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::OffsetWall(
                session_.Document(), args.value("wall_id", ""), args.value("new_id", "WALL_OFF"), args.value("offset_m", 2.0));
            if (!res.ok) { (void)session_.Undo(); return MakeToolResult(id, res.error, true).dump(); }
            return MakeToolResult(id, "Offset wall created: " + res.value).dump();
        }
        if (tool == "bim_add_ramp") {
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::AddRamp(
                session_.Document(), args.value("id", "RAMP_1"), "ADA Ramp", args.value("level_id", "LVL_1"),
                {0.0, 0.0, 0.0}, args.value("length_m", 6.0), args.value("width_m", 1.5), args.value("rise_m", 0.45));
            if (!res.ok) { (void)session_.Undo(); return MakeToolResult(id, res.error, true).dump(); }
            return MakeToolResult(id, "Created ramp: " + res.value).dump();
        }
        if (tool == "bim_check_ada_and_stairs") {
            const auto ada = BimCodeCompliance::CheckAdaCompliance(doc);
            const auto st = BimCodeCompliance::CheckStairCodeIbc(doc);
            json out = {{"adaChecks", ada.size()}, {"stairChecks", st.size()}};
            return MakeToolResult(id, out.dump(2)).dump();
        }
        if (tool == "bim_concrete_pour_estimate") {
            json arr = json::array();
            for (const auto& r : BimCodeCompliance::ComputeConcretePourByLevel(doc)) {
                arr.push_back({{"level", r.levelName}, {"m3", r.volumeM3}, {"yd3", r.volumeYd3}, {"trucks10Yd3", r.truckloads10Yd3}});
            }
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_steel_tonnage") {
            json arr = json::array();
            for (const auto& r : BimCodeCompliance::ComputeSteelTonnage(doc)) {
                arr.push_back({{"level", r.levelName}, {"members", r.memberCount}, {"metricTons", r.metricTons}});
            }
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_export_gltf") {
            const std::string outPath = args.value("output_path", "model.gltf");
            const auto g = GltfExporter::ExportSceneGltfJson(session_.BuildRenderScene());
            if (!g.ok) return MakeToolResult(id, g.error, true).dump();
            const auto wr = GltfExporter::WriteGltfFile(g.value, outPath);
            if (!wr.ok) return MakeToolResult(id, wr.error, true).dump();
            return MakeToolResult(id, "Exported glTF 2.0 to " + outPath).dump();
        }
        if (tool == "bim_check_beam_shear") {
            const auto res = BimBuildingSystems::CheckBeamShear(doc);
            json arr = json::array();
            for (const auto& r : res) arr.push_back({{"id", r.globalId}, {"vuKN", r.shearForceKN}, {"capKN", r.shearCapacityKN}, {"pass", r.pass}});
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_check_punching_shear") {
            const auto res = BimBuildingSystems::CheckPunchingShear(doc);
            json arr = json::array();
            for (const auto& r : res) arr.push_back({{"col", r.columnGlobalId}, {"vuKN", r.punchingLoadKN}, {"capKN", r.capacityKN}, {"pass", r.pass}});
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_estimate_sprinklers") {
            const auto s = BimBuildingSystems::EstimateSprinklersNfpa13(doc);
            return MakeToolResult(id, json{{"floorAreaM2", s.totalFloorAreaM2}, {"heads", s.headCount}}.dump(2)).dump();
        }
        if (tool == "bim_estimate_electrical_kva") {
            const auto e = BimBuildingSystems::EstimateElectricalAndLpd(doc);
            return MakeToolResult(id, json{{"totalKva", e.totalKva}, {"lpdWPerM2", e.lpdWPerM2}, {"circuits", e.recommendedPanelCircuits}, {"pass", e.lpdAshraePass}}.dump(2)).dump();
        }
        if (tool == "bim_check_thermal_ua") {
            const auto t = BimBuildingSystems::EstimateThermalPvAndLcc(doc);
            return MakeToolResult(id, json{{"uaWPerK", t.totalUaWPerK}, {"euiKwhM2Yr", t.estimatedEuiKwhPerM2Yr}, {"pvKwp", t.rooftopPvKwp}, {"npv30YrUsd", t.lifecycle30YrNpvUsd}}.dump(2)).dump();
        }
        if (tool == "bim_export_cobie_csv") {
            const std::filesystem::path dir(args.value("output_dir", "."));
            (void)BimEngineeringTools::WriteCsvFile(BimExportFormats::ExportCobieSpacesCsv(doc), dir / "cobie_spaces.csv");
            (void)BimEngineeringTools::WriteCsvFile(BimExportFormats::ExportCobieComponentsCsv(doc), dir / "cobie_components.csv");
            return MakeToolResult(id, "Exported COBie CSVs to " + PathText(dir)).dump();
        }
        if (tool == "bim_export_stl") {
            const std::string p = args.value("output_path", "model.stl");
            const auto wr = BimExportFormats::WriteBinaryFile(BimExportFormats::ExportSceneBinaryStl(session_.BuildRenderScene()), p);
            if (!wr.ok) return MakeToolResult(id, wr.error, true).dump();
            return MakeToolResult(id, "Exported binary STL to " + p).dump();
        }
        if (tool == "bim_export_geojson") {
            const std::string p = args.value("output_path", "footprint.geojson");
            const auto wr = BuildingAnalysisAdapters::WriteTextFile(BimExportFormats::ExportFootprintGeoJson(doc), p);
            if (!wr.ok) return MakeToolResult(id, wr.error, true).dump();
            return MakeToolResult(id, "Exported GeoJSON to " + p).dump();
        }
        if (tool == "bim_validate_ifc4") {
            const auto step = doc.SerializeIfc4();
            if (!step.ok) return MakeToolResult(id, step.error, true).dump();
            const auto val = IfcDocument::ValidateIfc4Text(step.value);
            if (!val.ok) return MakeToolResult(id, val.error, true).dump();
            return MakeToolResult(id, "IFC4 VALID: " + std::to_string(val.value) + " STEP entities.").dump();
        }
        if (tool == "bim_check_story_drift") {
            const auto r = BimEngineeringAdvanced::CheckStoryDrift(doc);
            return MakeToolResult(id, json{{"driftMm", r.lateralDriftMm}, {"allowableMm", r.allowableDriftMm}, {"pass", r.pass}}.dump(2)).dump();
        }
        if (tool == "bim_check_footing_eccentricity") {
            json arr = json::array();
            for (const auto& r : BimEngineeringAdvanced::CheckFootingEccentricity(doc)) {
                arr.push_back({{"id", r.footingGlobalId}, {"e", r.eccentricityM}, {"kern", r.kernLimitM}, {"pass", r.pass}});
            }
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_check_ventilation_62_1") {
            json arr = json::array();
            for (const auto& v : BimEngineeringAdvanced::CheckVentilationAshrae621(doc)) {
                arr.push_back({{"space", v.spaceGlobalId}, {"occ", v.occupants}, {"cfm", v.requiredOutdoorCfm}});
            }
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_estimate_plumbing_fixtures") {
            const auto p = BimEngineeringAdvanced::EstimatePlumbingFixturesIpc(doc);
            return MakeToolResult(id, json{{"occupants", p.totalOccupants}, {"wc", p.waterClosets}, {"lav", p.lavatories}, {"ada", p.adaStalls}}.dump(2)).dump();
        }
        if (tool == "bim_check_snow_load") {
            const auto s = BimEngineeringAdvanced::ComputeSnowLoadAsce7(doc);
            return MakeToolResult(id, json{{"flatSnowKPa", s.flatRoofSnowKPa}, {"totalSnowKN", s.totalRoofSnowKN}}.dump(2)).dump();
        }
        if (tool == "bim_check_floor_vibration") {
            const auto f = BimEngineeringAdvanced::CheckFloorVibration(doc);
            return MakeToolResult(id, json{{"freqHz", f.fundamentalFreqHz}, {"minHz", f.minComfortHz}, {"pass", f.pass}}.dump(2)).dump();
        }
        if (tool == "bim_check_iecc_envelope") {
            const auto r = BimEngineeringAdvanced::CheckIeccEnvelope(doc);
            return MakeToolResult(id, json{{"zone", r.climateZone}, {"wwrPct", r.avgWwrPct}, {"roofR", r.roofRValue}, {"pass", r.pass}}.dump(2)).dump();
        }
        if (tool == "bim_leed_precheck") {
            const auto l = BimEngineeringAdvanced::ComputeLeedPrecheck(doc);
            return MakeToolResult(id, json{{"credits", l.estimatedCredits}, {"tier", l.projectedTier}, {"cisternL", l.rainwaterCisternL}}.dump(2)).dump();
        }
        if (tool == "bim_purge_unused_types") {
            const int n = BimEngineeringAdvanced::PurgeUnusedFamilyTypes(session_.Document());
            return MakeToolResult(id, "Unused FamilyType count: " + std::to_string(n)).dump();
        }
        if (tool == "bim_compute_model_fingerprint") {
            return MakeToolResult(id, BimMeshReports::ComputeModelFingerprintHex(doc)).dump();
        }
        if (tool == "bim_export_markdown_report") {
            const std::string p = args.value("output_path", "report.md");
            const auto wr = BuildingAnalysisAdapters::WriteTextFile(BimMeshReports::GenerateMarkdownReport(doc), p);
            if (!wr.ok) return MakeToolResult(id, wr.error, true).dump();
            return MakeToolResult(id, "Exported Markdown report to " + p).dump();
        }
        if (tool == "bim_export_jsonl") {
            const std::string p = args.value("output_path", "elements.jsonl");
            const auto wr = BuildingAnalysisAdapters::WriteTextFile(BimMeshReports::ExportElementsJsonl(doc), p);
            if (!wr.ok) return MakeToolResult(id, wr.error, true).dump();
            return MakeToolResult(id, "Exported JSONL stream to " + p).dump();
        }
        if (tool == "bim_export_ascii_stl") {
            const std::string p = args.value("output_path", "model_ascii.stl");
            const auto wr = BuildingAnalysisAdapters::WriteTextFile(BimMeshReports::ExportSceneAsciiStl(session_.BuildRenderScene()), p);
            if (!wr.ok) return MakeToolResult(id, wr.error, true).dump();
            return MakeToolResult(id, "Exported ASCII STL to " + p).dump();
        }
        if (tool == "bim_add_x_brace") {
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::AddXBrace(
                session_.Document(), args.value("id_prefix", "XB1"), args.value("level_id", "LVL_1"), {0, 0, 0}, {6, 0, 0});
            if (!res.ok) { (void)session_.Undo(); return MakeToolResult(id, res.error, true).dump(); }
            return MakeToolResult(id, "Created X-brace pair.").dump();
        }
        if (tool == "bim_seed_catalog") {
            const auto s = BimEngineeringAdvanced::SeedAndAuditCatalog(session_.Document());
            return MakeToolResult(id, json{{"steelSeeded", s.steelShapesSeeded}, {"concreteSeeded", s.concreteSectionsSeeded}, {"unused", s.unusedTypeCount}}.dump(2)).dump();
        }
        if (tool == "bim_detect_clashes") {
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
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_autofix_clash") {
            const std::string cid = args.value("clash_id", "");
            session_.PushUndoSnapshot();
            const bool fixed = session_.Document().AutoFixClash(cid, 0.05);
            if (!fixed) {
                (void)session_.Undo();
                return MakeToolResult(id, "Clash not found or could not be auto-fixed: " + cid, true).dump();
            }
            return MakeToolResult(id, "Auto-fixed clash " + cid + ". Remaining clashes: " +
                                          std::to_string(session_.Document().DetectClashes(true, 0.0).size())).dump();
        }
        if (tool == "bim_audit_model") {
            const auto report = BimModelAudit::RunAudit(doc);
            return MakeToolResult(id, BimModelAudit::FormatReportText(report)).dump();
        }
        if (tool == "bim_add_wall") {
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::AddWallBetween(
                session_.Document(),
                args.value("id", "WALL_MCP"),
                args.value("name", "AI Wall"),
                args.value("level_id", "LVL_1"),
                {args.value("x0", 0.0), args.value("y0", 0.0), 0.0},
                {args.value("x1", 4.0), args.value("y1", 0.0), 0.0});
            if (!res.ok) {
                (void)session_.Undo();
                return MakeToolResult(id, res.error, true).dump();
            }
            return MakeToolResult(id, "Created wall " + res.value).dump();
        }
        if (tool == "bim_add_column") {
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::AddStructuralColumn(
                session_.Document(),
                args.value("id", "COL_MCP"),
                args.value("name", "AI Column"),
                args.value("base_level", "LVL_1"),
                args.value("top_level", "LVL_3"),
                args.value("x", 3.0),
                args.value("y", 3.0));
            if (!res.ok) { (void)session_.Undo(); return MakeToolResult(id, res.error, true).dump(); }
            return MakeToolResult(id, "Created column " + res.value).dump();
        }
        if (tool == "bim_add_beam") {
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::AddStructuralBeam(
                session_.Document(),
                args.value("id", "BEAM_MCP"),
                args.value("name", "AI Beam"),
                args.value("level_id", "LVL_2"),
                {args.value("x0", 0.5), args.value("y0", 3.0), 0.0},
                {args.value("x1", 11.5), args.value("y1", 3.0), 0.0});
            if (!res.ok) { (void)session_.Undo(); return MakeToolResult(id, res.error, true).dump(); }
            return MakeToolResult(id, "Created beam " + res.value).dump();
        }
        if (tool == "bim_add_stair") {
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::AddStair(
                session_.Document(),
                args.value("id", "STAIR_MCP"),
                args.value("name", "AI Stair"),
                args.value("base_level", "LVL_1"),
                args.value("top_level", "LVL_2"),
                args.value("min_x", 1.0),
                args.value("min_y", 7.0),
                1.4, 4.2, args.value("steps", 12));
            if (!res.ok) { (void)session_.Undo(); return MakeToolResult(id, res.error, true).dump(); }
            return MakeToolResult(id, "Created stair " + res.value).dump();
        }
        if (tool == "bim_undo") {
            return MakeToolResult(id, session_.Undo() ? "Undid last operation." : "Nothing to undo.").dump();
        }
        if (tool == "bim_export_ifc") {
            const std::string path = args.value("output_path", "");
            const auto res = session_.Document().ExportIfc4(path);
            if (!res.ok) return MakeToolResult(id, res.error, true).dump();
            return MakeToolResult(id, "Exported IFC4 to " + path).dump();
        }
        if (tool == "bim_adjust_level") {
            session_.PushUndoSnapshot();
            const int n = BimConstraints::AdjustLevelElevation(
                session_.Document(),
                args.value("level_id", "LVL_2"),
                args.value("new_elevation_m", 4.0));
            return MakeToolResult(id, "Adjusted level elevation. Updated " + std::to_string(n) + " constrained element(s).").dump();
        }
        if (tool == "bim_array_linear") {
            session_.PushUndoSnapshot();
            const auto ids = BimConstraints::CopyArrayLinear(
                session_.Document(),
                args.value("element_id", ""),
                args.value("count", 1),
                args.value("dx", 1.5),
                args.value("dy", 0.0),
                args.value("dz", 0.0));
            return MakeToolResult(id, "Created " + std::to_string(ids.size()) + " arrayed copy(ies).").dump();
        }
        if (tool == "bim_mirror_element") {
            session_.PushUndoSnapshot();
            const std::string ax = args.value("axis", "X");
            const std::string mId = BimConstraints::MirrorElement(
                session_.Document(),
                args.value("element_id", ""),
                ax.empty() ? 'X' : ax[0],
                args.value("plane_coord", 6.0));
            if (mId.empty()) { (void)session_.Undo(); return MakeToolResult(id, "Mirror failed.", true).dump(); }
            return MakeToolResult(id, "Mirrored element -> " + mId).dump();
        }
        if (tool == "bim_material_carbon_takeoff") {
            json arr = json::array();
            for (const auto& r : BimConstraints::ComputeMaterialCarbonTakeoff(doc)) {
                arr.push_back({
                    {"material", r.materialName},
                    {"volumeM3", r.volumeM3},
                    {"massKg", r.estimatedMassKg},
                    {"embodiedCarbonKgCO2e", r.embodiedCarbonKgCO2e},
                });
            }
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_column_load_takedown") {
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
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_detect_mep_fittings") {
            json arr = json::array();
            for (const auto& f : BimEngineeringTools::DetectMepFittings(doc)) {
                arr.push_back({
                    {"elementA", f.elementAGlobalId},
                    {"elementB", f.elementBGlobalId},
                    {"fittingType", f.fittingType},
                });
            }
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_route_around_clash") {
            const std::string cid = args.value("clash_id", "");
            session_.PushUndoSnapshot();
            const auto res = BimAuthoring::RouteAroundClash(session_.Document(), cid, 0.08);
            if (!res.ok) { (void)session_.Undo(); return MakeToolResult(id, res.error, true).dump(); }
            return MakeToolResult(id, "Re-routed clash " + cid + " into " + std::to_string(res.value.size()) + " segments.").dump();
        }
        if (tool == "bim_list_worksets") {
            BimWorksetManager wm;
            json arr = json::array();
            for (const auto& ws : wm.Worksets()) {
                arr.push_back({{"id", ws.id}, {"name", ws.name}, {"visible", ws.visible}, {"owner", ws.owner}});
            }
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_export_sheet_svg") {
            const std::string sname = args.value("sheet", "A101");
            const std::string path = args.value("output_path", "");
            if (sname == "P101") {
                const auto psvg = SheetComposer::ComposeScheduleSheetSvg(doc);
                if (!psvg.ok) return MakeToolResult(id, psvg.error, true).dump();
                const auto pw = SheetComposer::WriteSheetSvg(psvg.value, path);
                if (!pw.ok) return MakeToolResult(id, pw.error, true).dump();
                return MakeToolResult(id, "Exported sheet P101 to " + path).dump();
            }
            DrawingSheet sheet = SheetComposer::BuildDefaultA101Sheet(doc);
            if (sname == "A201") sheet = SheetComposer::BuildDefaultA201Sheet(doc);
            else if (sname == "S101") sheet = SheetComposer::BuildDefaultS101Sheet(doc);
            else if (sname == "M101") sheet = SheetComposer::BuildDefaultM101Sheet(doc);
            const auto svg = SheetComposer::ComposeSheetSvg(doc, sheet);
            if (!svg.ok) return MakeToolResult(id, svg.error, true).dump();
            const auto w = SheetComposer::WriteSheetSvg(svg.value, path);
            if (!w.ok) return MakeToolResult(id, w.error, true).dump();
            return MakeToolResult(id, "Exported sheet " + sname + " to " + path).dump();
        }
        if (tool == "bim_bimify") {
            const bool onlyGen = args.value("only_generic", false);
            session_.PushUndoSnapshot();
            const auto rep = BimAutoClassifier::ClassifyDocument(session_.Document(), onlyGen);
            json out = {{"scanned", rep.scannedCount}, {"classified", rep.classifiedCount}, {"avgConfidence", rep.averageConfidence}};
            return MakeToolResult(id, out.dump(2)).dump();
        }
        if (tool == "bim_catalog_list") {
            json arr = json::array();
            for (const auto& f : BuiltInFamilyCatalog::AllFamilies()) {
                arr.push_back({{"id", f.familyId}, {"name", f.familyName}});
            }
            return MakeToolResult(id, arr.dump(2)).dump();
        }
        if (tool == "bim_route_mep") {
            const std::string pfx = args.value("prefix", "MCP_MEP");
            const std::string lvl = args.value("level_id", "LVL_1");
            session_.PushUndoSnapshot();
            const auto res = MepRouter::RouteOrthogonal(
                session_.Document(), pfx, lvl, IfcElementType::Duct,
                {args.value("x0", 1.0), args.value("y0", 1.0), args.value("z0", 2.8)},
                {args.value("x1", 9.0), args.value("y1", 6.0), args.value("z1", 2.8)}, 0.25);
            if (!res.ok) return MakeToolResult(id, res.error, true).dump();
            json out = {{"segments", res.value.segmentIds.size()}, {"elbows", res.value.elbowCount},
                        {"lengthM", res.value.totalLengthM}, {"pressureDropPa", res.value.estimatedPressureDropPa}};
            return MakeToolResult(id, out.dump(2)).dump();
        }
        if (tool == "bim_solar_study") {
            const auto sp = SolarStudyAnalyzer::ComputeSolarPosition(
                args.value("latitude_deg", 40.7), args.value("day_of_year", 172), args.value("solar_hour", 9.0));
            const auto shadows = SolarStudyAnalyzer::ComputeDocumentShadows(doc, sp, 0.0);
            double area = 0.0;
            for (const auto& s : shadows) area += s.areaM2;
            json out = {{"altitudeDeg", sp.altitudeDeg}, {"azimuthDeg", sp.azimuthDeg},
                        {"isDaylight", sp.isDaylight}, {"shadedAreaM2", area}};
            return MakeToolResult(id, out.dump(2)).dump();
        }
        if (tool == "bim_rebar_summary") {
            const Aabb3 col{{0.0, 0.0, 0.0}, {0.40, 0.40, 3.60}};
            const auto cage = StructuralDetailer::BuildColumnRebarCage("REB_COL_1", col);
            const auto conn = StructuralDetailer::BuildBoltedGussetConnection("CONN_1", {2.0, 0.0, 3.2});
            json out = {{"rebarBars", cage.longitudinalBarCount}, {"stirrups", cage.stirrupCount},
                        {"rebarWeightKg", cage.estimatedWeightKg}, {"bolts", conn.boltCount},
                        {"shearCapKn", conn.estimatedShearCapacityKn}};
            return MakeToolResult(id, out.dump(2)).dump();
        }
        if (tool == "bim_scale_bench") {
            const auto n = static_cast<std::size_t>(std::max(100, args.value("element_count", 10000)));
            const auto b = BimSpatialIndex::RunScaleBenchmark(n);
            json out = {{"n", b.elementCount}, {"buildMs", b.bvhBuildMs},
                        {"aabbMs", b.aabbQueryMs}, {"ray1000Ms", b.raycast1000Ms}, {"clashMs", b.broadphaseClashMs}};
            return MakeToolResult(id, out.dump(2)).dump();
        }
        if (tool == "bim_export_html_report") {
            const std::string path = args.value("output_path", "");
            const auto w = BimProjectReport::WriteHtmlFile(BimProjectReport::GenerateHtmlReport(doc), path);
            if (!w.ok) return MakeToolResult(id, w.error, true).dump();
            return MakeToolResult(id, "Exported HTML report to " + path).dump();
        }
        return MakeError(id, -32601, "Unknown tool: " + tool).dump();
    }

    return MakeError(id, -32601, "Method not found: " + method).dump();
}

void BimMcpServer::RunStdioLoop(std::istream& in, std::ostream& out) {
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        const std::string resp = HandleJsonLine(line);
        if (!resp.empty()) {
            out << resp << "\n" << std::flush;
        }
    }
}

} // namespace spark3d::bim
