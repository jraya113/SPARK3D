#include "spark3d/bim/mcp_server.hpp"

#include "mcp_tools.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/project_report.hpp"
#include "spark3d/bim/sheet_composer.hpp"

#include <exception>
#include <istream>
#include <ostream>
#include <string>
#include <utility>

namespace spark3d::bim::mcp {

json MakeError(const json& id, int code, const std::string& message) {
    return {{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
}

json MakeToolResult(const json& id, const std::string& text, bool isError) {
    return {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", {
            {"content", json::array({{{"type", "text"}, {"text", text}}})},
            {"isError", isError},
        }},
    };
}

} // namespace spark3d::bim::mcp

namespace spark3d::bim {

using mcp::json;
using mcp::MakeError;

namespace {

std::string Initialize(const json& id) {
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

std::string ListPrompts(const json& id) {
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

std::string GetPrompt(const json& id, const json& params) {
    const std::string pname = params.value("name", "clash_review");
    const std::string msg = (pname == "code_audit")
                                ? "Run bim_check_ada_and_stairs, bim_egress_check, bim_check_thermal_ua, and summarize pass/fail items."
                                : "Call bim_detect_clashes, inspect each clash, and suggest bim_route_around_clash or bim_autofix_clash.";
    return json{{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"description", pname}, {"messages", json::array({{{"role", "user"}, {"content", {{"type", "text"}, {"text", msg}}}}})}}}}.dump();
}

std::string ListResources(const json& id) {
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

std::string ReadResource(const json& id, const json& params, const BimViewerSession& session) {
    const std::string uri = params.value("uri", "");
    const auto& doc = session.Document();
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

std::string CallTool(const json& id, const json& params, BimViewerSession& session) {
    const std::string tool = params.value("name", "");
    const json args = params.contains("arguments") && params["arguments"].is_object()
                          ? params["arguments"]
                          : json::object();
    for (const mcp::ToolTable* table : {&mcp::LookingTools(), &mcp::EditingTools(), &mcp::CheckingTools(), &mcp::FileTools()}) {
        if (const auto found = table->find(tool); found != table->end()) {
            return found->second({id, args, session});
        }
    }
    return MakeError(id, -32601, "Unknown tool: " + tool).dump();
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
        return Initialize(id);
    }
    if (method == "prompts/list") {
        return ListPrompts(id);
    }
    if (method == "prompts/get") {
        return GetPrompt(id, params);
    }
    if (method == "resources/list") {
        return ListResources(id);
    }
    if (method == "resources/read") {
        return ReadResource(id, params, session_);
    }
    if (method == "tools/list") {
        return json{{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"tools", mcp::ToolList()}}}}.dump();
    }
    if (method == "tools/call") {
        return CallTool(id, params, session_);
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
