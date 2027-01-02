#include "spark3d/services/mcp/mcp_server.hpp"

#include "builtin_tools.hpp"
#include "json_rpc.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/services/automation/rule_engine.hpp"
#include "stdout_guard.hpp"
#include "tool_arguments.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace spark3d::services::mcp {

namespace {

constexpr const char* kInstructions =
    "Spark Designer is a parametric CAD program, and these tools work on the part that is open in it. Lengths are in mm and "
    "angles in degrees, but sin, cos and tan in formulas take radians, as in sin(deg2rad(30)). Call list_features and list_bodies first. A part is a list of features: a Sketch, an "
    "ExtrudeSketch of it, a Hole in a face, a Fillet of edges and so on. list_feature_types names the kinds, and with types it says what those take. "
    "Use parameters of the part (set_parameters) and formulas for sizes that belong together, so that the person can "
    "change them later. IDs of faces and edges can change after a change to the part, so list them again. Each change "
    "is one step that undo takes back. For a task with several changes, call begin_job first and end_job last if there are "
    "such tools, so that one undo takes back all of it. When a change fails, the part stays as it was and the error says why. When there "
    "are tools for files and drawings: save the part before make_drawing, look at every sheet before export_drawing, and "
    "use show_document to go back to the part, because a drawing is a document of its own. Build each part of an "
    "assembly in a document of its own (new_document, save_document), then place them (place_part) in a new assembly and connect them with Constraint. Never replace a file unless "
    "the person said so.";

constexpr const char* kRemodelSteps =
    "Rebuild %BODY% as a part with editable features. It has a shape but no history, for example because it was "
    "imported from a STEP file.\n\n"
    "1. Measure it. Use list_bodies for its size, list_faces and list_edges for flat faces, cylinders and radii, and "
    "cross_section through the middle and through holes for walls and depths. If there is a tool called look, use it to "
    "see the shape. If there is a tool called find_features, try it first on an imported body: it puts features in the "
    "place of the import and says how far the result is from the original. When that matches, give the features clear "
    "names, make the main sizes parameters, and go on with step 6. Otherwise undo it and rebuild the part yourself.\n"
    "2. Decide how a designer would have made the part: one main shape, then what is added and cut away, then holes, "
    "and fillets and chamfers last. Look for symmetry and for patterns of equal holes.\n"
    "3. Round measured sizes only when the difference is less than 0.001 mm. Make the main sizes parameters with clear "
    "names.\n"
    "4. Build the new body beside the features that exist, in the same position as the original. Give every feature a "
    "clear name. Never change or remove the original body.\n"
    "5. After the main shape and after every few features, call compare with the original and the new body. The boxes "
    "of the regions show where material is missing or too much. Correct the features until the match is above 0.9999 or "
    "no better match is possible.\n"
    "6. Tell the person the final match, what still differs and where, and which parameters they can change. Say it "
    "plainly when some shape could not be rebuilt.";

/// The name that a program gives itself, for the person to read. Empty when it gives none.
std::string ClientName(const json& initializeParams) {
    const json info = initializeParams.is_object() ? initializeParams.value("clientInfo", json()) : json();
    for (const char* key : {"title", "name"}) {
        if (info.is_object() && info.contains(key) && info[key].is_string() && !info[key].get_ref<const std::string&>().empty()) {
            return info[key].get<std::string>();
        }
    }
    return {};
}

/// The versions of the protocol that this server can speak. They differ in nothing that it uses.
constexpr std::array kProtocolVersions{"2025-06-18", "2025-03-26", "2024-11-05"};

} // namespace

McpServer::McpServer(
    document::ICommandSession& session,
    ViewportRefreshCallback onMutated)
    : session_(session),
      onMutated_(std::move(onMutated)) {}

void McpServer::AddTool(ExtraTool tool) {
    extraTools_.push_back(std::move(tool));
}

void McpServer::SetDocumentThread(std::function<bool(const std::function<void()>&)> run) {
    documentThread_ = std::move(run);
}

void McpServer::SetChangeGate(std::function<std::string()> gate) {
    changeGate_ = std::move(gate);
}

void McpServer::SetClientLog(std::function<void(const std::string&)> log) {
    clientLog_ = std::move(log);
}

void McpServer::SetCallStart(std::function<void(const std::string&)> start) {
    callStart_ = std::move(start);
}

void McpServer::SetCallLog(std::function<void(const std::string&, bool, const std::string&)> log) {
    callLog_ = std::move(log);
}

std::string McpServer::BuildToolsListResponse(const std::string& idJson) const {
    json list = json::array();
    const auto add = [&list](const std::string& name, const std::string& description, json schema, bool changes) {
        list.push_back({{"name", name}, {"description", description}, {"inputSchema", std::move(schema)}, {"annotations", {{"readOnlyHint", !changes}, {"openWorldHint", false}}}});
    };
    for (const auto& tool : BuiltInTools()) {
        add(tool.name, tool.description, tool.schema, tool.changes);
    }
    for (const auto& tool : extraTools_) {
        add(tool.name, tool.description, json::parse(tool.schema), tool.changes);
    }
    return MakeResult(json::parse(idJson), {{"tools", std::move(list)}});
}

std::string McpServer::HandleToolCall(
    const std::string& idJson,
    const std::string& name,
    const std::string& givenJson) {
    const json id = json::parse(idJson);

    const auto isNamed = [&name](const auto& tool) { return tool.name == name; };
    const auto& builtIn = BuiltInTools();
    const auto tool = std::find_if(builtIn.begin(), builtIn.end(), isNamed);
    const auto extra = std::find_if(extraTools_.begin(), extraTools_.end(), isNamed);
    if (tool == builtIn.end() && extra == extraTools_.end()) {
        return MakeError(id, -32602, "Unknown tool: " + name);
    }
    const json schema = tool != builtIn.end() ? tool->schema : json::parse(extra->schema);
    const json args = WithoutEmptyOptions(json::parse(givenJson), schema);
    const std::string argsJson = Dump(args);
    if (const auto error = CheckAgainstSchema(args, schema, "arguments"); !error.empty()) {
        return MakeError(id, -32602, "Invalid tool arguments: " + error);
    }

    if (callStart_) {
        callStart_(name);
    }
    const bool changes = tool != builtIn.end() ? tool->changes : extra->changes;
    const auto refused = [&]() { return changes && changeGate_ ? changeGate_() : std::string(); };
    ToolAnswer answer;
    std::string failure;
    // An exception must not pass through the event loop of another thread, and the log has to hear of it.
    const auto guarded = [&failure](const auto& work) {
        try {
            work();
        } catch (const std::exception& ex) {
            failure = ex.what();
        } catch (...) {
            failure = "Internal error"; // OCCT can throw types that do not derive from std::exception.
        }
    };
    if (tool == builtIn.end()) {
        guarded([&]() {
            std::string reason;
            const auto ask = [&]() { reason = refused(); };
            if (!documentThread_) {
                ask();
            } else if (changes && !documentThread_(ask)) {
                reason = "Spark Designer has stopped the connection";
            }
            answer = reason.empty() ? extra->run(argsJson) : ToolAnswer{false, reason, {}};
        });
    } else {
        bool changed = false;
        const auto action = [&]() {
            guarded([&]() {
                const std::string reason = refused();
                answer = reason.empty() ? UseDocument(name, argsJson, changed) : ToolAnswer{false, reason, {}};
                if (changed && onMutated_) {
                    onMutated_();
                }
            });
        };
        if (!documentThread_) {
            action();
        } else if (!documentThread_(action)) {
            answer = {false, "Spark Designer has stopped the connection", {}};
        }
    }
    if (callLog_) {
        const bool ok = answer.ok && failure.empty();
        callLog_(name, ok, ok ? std::string() : failure.empty() ? answer.text : failure);
    }
    if (!failure.empty()) {
        return MakeError(id, -32603, "Internal error: " + failure);
    }
    json content = json::array();
    if (!answer.pngBase64.empty()) {
        content.push_back({{"type", "image"}, {"data", answer.pngBase64}, {"mimeType", "image/png"}});
    }
    if (!answer.text.empty() || content.empty()) {
        content.push_back({{"type", "text"}, {"text", answer.text}});
    }
    return MakeResult(id, {{"isError", !answer.ok}, {"content", std::move(content)}});
}

ToolAnswer McpServer::UseDocument(const std::string& name, const std::string& argsJson, bool& changed) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto& commands = automation::ModelApi::Commands();
    const auto command = std::find_if(commands.begin(), commands.end(), [&name](const auto& c) { return c.name == name; });
    if (command != commands.end()) {
        auto result = automation::ModelApi(session_).Call(name, argsJson);
        changed = command->changes && result.ok;
        return {result.ok, result.ok ? std::move(result.value) : std::move(result.error), {}};
    }
    const json args = json::parse(argsJson);
    if (name == "mesh_assign_boundary") {
        BoundaryAssignment ba;
        ba.groupName = args.at("group_name").get<std::string>();
        ba.bodyId = args.value("body_id", "body_1");
        ba.faceIds = args.at("face_ids").get<std::vector<std::string>>();
        if (ba.groupName.empty()) {
            return {false, "group_name must not be empty", {}};
        }
        boundaries_[ba.groupName] = ba;
        return {true, Dump({{"group_name", ba.groupName}, {"face_count", ba.faceIds.size()}}), {}};
    }
    if (name == "sim_get_summary") {
        return {true, Dump({
                          {"available", simSummary_.available},
                          {"solver", simSummary_.solver},
                          {"maxVonMisesMPa", simSummary_.maxVonMisesMPa},
                          {"maxDisplacementMm", simSummary_.maxDisplacementMm},
                          {"message", simSummary_.message},
                      }), {}};
    }
    // automation_trade_study
    const std::string featureId = args.value("feature_id", "");
    const std::string bodyId = args.value("body_id", "body_1");
    const std::string paramName = args.value("param_name", "dz");
    const double density = args.value("density_kg_m3", 2700.0);
    const double loadN = args.value("load_n", 1000.0);

    automation::RuleEngine engine;
    if (args.contains("rules") && args["rules"].is_array()) {
        for (const auto& r : args["rules"]) {
            engine.AddRule({
                r.value("name", r.value("target", "rule")),
                r.value("target", ""),
                r.value("expression", ""),
            });
        }
    }

    std::vector<automation::DesignTableRow> rows;
    if (args.contains("values") && args["values"].is_array()) {
        int idx = 1;
        for (const auto& val : args["values"]) {
            automation::DesignTableRow row;
            row.configName = "cfg_" + std::to_string(idx++);
            row.parameterOverrides[paramName] = val.get<double>();
            rows.push_back(std::move(row));
        }
    }

    const auto sweep = engine.RunDesignTableSweep(
        session_, featureId, bodyId, paramName, rows, density, loadN);
    json arr = json::array();
    bool allOk = !sweep.empty();
    for (const auto& pt : sweep) {
        allOk = allOk && pt.ok;
        arr.push_back({
            {"config", pt.configName},
            {"ok", pt.ok},
            {"param", paramName},
            {"value", pt.drivenValue},
            {"volumeMm3", pt.volumeMm3},
            {"massKg", pt.massKg},
            {"maxVonMisesMPa", pt.estimatedMaxStressMPa},
            {"error", pt.error},
        });
    }
    // A failed row can come after rows, or parameters of the same row, that were applied.
    changed = !sweep.empty();
    return {allOk, Dump({{"feature_id", featureId}, {"body_id", bodyId}, {"points", arr}}), {}};
}

std::string McpServer::HandleJsonRpc(const std::string& requestJson) {
    json id = nullptr;
    try {
        json req;
        try {
            req = ParseBounded(requestJson);
        } catch (const std::exception& ex) {
            return MakeError(nullptr, -32700, std::string("Parse error: ") + ex.what());
        }
        if (!req.is_object()) {
            return MakeError(nullptr, -32600, "Request must be a single JSON object");
        }
        const bool hasId = req.contains("id");
        if (hasId) {
            if (!req["id"].is_string() && !req["id"].is_number() && !req["id"].is_null()) {
                return MakeError(nullptr, -32600, "id must be a string or a number");
            }
            id = req["id"];
        }
        if (!req.contains("jsonrpc") || req["jsonrpc"] != "2.0" ||
            !req.contains("method") || !req["method"].is_string()) {
            return MakeError(id, -32600, "Invalid JSON-RPC 2.0 request");
        }
        if (!hasId) {
            // Notification: no response per JSON-RPC 2.0 spec.
            return {};
        }
        return DispatchRequest(Dump(id), req["method"].get<std::string>(),
                               req.contains("params") ? Dump(req["params"]) : std::string{});
    } catch (const std::exception& ex) {
        return MakeError(id, -32603, std::string("Internal error: ") + ex.what());
    } catch (...) {
        // OCCT can throw types that do not derive from std::exception.
        return MakeError(id, -32603, "Internal error");
    }
}

std::string McpServer::DispatchRequest(
    const std::string& idJson,
    const std::string& method,
    const std::string& paramsJson) {
    const json id = json::parse(idJson);
    if (method == "initialize") {
        const json params = paramsJson.empty() ? json::object() : json::parse(paramsJson);
        const json wanted = params.is_object() ? params.value("protocolVersion", json()) : json();
        if (const std::string name = ClientName(params); clientLog_ && !name.empty()) {
            clientLog_(name);
        }
        const bool known = std::any_of(kProtocolVersions.begin(), kProtocolVersions.end(), [&](const char* v) { return wanted == v; });
        return MakeResult(id, {
            {"protocolVersion", known ? wanted : json(kProtocolVersions.front())},
            {"serverInfo", {{"name", "spark3d-mcp"}, {"version", SPARK3D_VERSION}}},
            {"capabilities", {{"tools", json::object()}, {"prompts", json::object()}}},
            {"instructions", kInstructions},
        });
    }
    if (method == "prompts/list") {
        return MakeResult(id, {{"prompts", json::array({{
            {"name", "remodel_part"},
            {"title", "Rebuild a part with editable features"},
            {"description", "Measures a body without history, rebuilds it with features and compares the two"},
            {"arguments", json::array({{{"name", "body"}, {"description", "Body to rebuild, by ID or name. Not needed when there is only one"}, {"required", false}}})},
        }})}});
    }
    if (method == "prompts/get") {
        const json params = paramsJson.empty() ? json::object() : json::parse(paramsJson);
        if (!params.is_object() || params.value("name", json()) != "remodel_part") {
            return MakeError(id, -32602, "Unknown prompt");
        }
        const json arguments = params.value("arguments", json::object());
        const json body = arguments.is_object() ? arguments.value("body", json()) : json();
        std::string text = kRemodelSteps;
        constexpr std::string_view kBody = "%BODY%";
        text.replace(text.find(kBody), kBody.size(), body.is_string() ? "the body \"" + body.get<std::string>() + "\"" : "the body in this document");
        return MakeResult(id, {
            {"description", "Rebuild a part with editable features"},
            {"messages", json::array({{{"role", "user"}, {"content", {{"type", "text"}, {"text", text}}}}})},
        });
    }
    if (method == "ping") {
        return MakeResult(id, json::object());
    }
    if (method == "tools/list") {
        return BuildToolsListResponse(idJson);
    }
    if (method == "tools/call") {
        const json params = paramsJson.empty() ? json() : json::parse(paramsJson);
        if (!params.is_object()) {
            return MakeError(id, -32602, "Missing params object for tools/call");
        }
        if (!params.contains("name") || !params["name"].is_string()) {
            return MakeError(id, -32602, "params.name must be a string");
        }
        const std::string argsJson = params.contains("arguments") && !params["arguments"].is_null() ? Dump(params["arguments"]) : "{}";
        return HandleToolCall(idJson, params["name"].get<std::string>(), argsJson);
    }
    return MakeError(id, -32601, "Method not found: " + method);
}

void McpServer::RunStdioLoop(std::atomic<bool>* stopFlag) {
    StdoutIsolationGuard guard(/*redirectOsFd=*/true);
    std::string line;
    while (std::getline(std::cin, line)) {
        if (stopFlag && stopFlag->load()) {
            break;
        }
        if (line.empty()) {
            continue;
        }
        const std::string resp = HandleJsonRpc(line);
        if (!resp.empty()) {
            guard.WriteProtocolLine(resp);
        }
    }
}

void McpServer::RunStreamLoop(
    std::istream& in,
    std::ostream& out,
    std::atomic<bool>* stopFlag) {
    StdoutIsolationGuard guard(/*redirectOsFd=*/false);
    std::string line;
    while (std::getline(in, line)) {
        if (stopFlag && stopFlag->load()) {
            break;
        }
        if (line.empty()) {
            continue;
        }
        const std::string resp = HandleJsonRpc(line);
        if (!resp.empty()) {
            out << resp << '\n' << std::flush;
        }
    }
}

std::vector<BoundaryAssignment> McpServer::GetBoundaries() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<BoundaryAssignment> out;
    out.reserve(boundaries_.size());
    for (const auto& [k, v] : boundaries_) {
        out.push_back(v);
    }
    return out;
}

void McpServer::SetSimulationSummary(const SimulationSummary& summary) {
    std::lock_guard<std::mutex> lock(mutex_);
    simSummary_ = summary;
}

SimulationSummary McpServer::GetSimulationSummary() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return simSummary_;
}

} // namespace spark3d::services::mcp
