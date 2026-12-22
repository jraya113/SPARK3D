#include "spark3d/services/mcp/mcp_server.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/services/automation/rule_engine.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <io.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace spark3d::services::mcp {

namespace {

/// RAII guard that silences OCCT stdout printers, redirects std::cout onto std::cerr,
/// and optionally duplicates/redirects OS fd 1 -> fd 2 so library C/C++ stdout warnings
/// cannot pollute a stdio JSON-RPC transport.
class StdoutIsolationGuard {
public:
    explicit StdoutIsolationGuard(bool redirectOsFd)
        : redirectOsFd_(redirectOsFd),
          savedCoutBuf_(std::cout.rdbuf(std::cerr.rdbuf())) {
        kernel::KernelAdapter::SilenceStdoutDiagnostics();
        std::fflush(stdout);
        if (redirectOsFd_) {
#ifdef _WIN32
            savedStdoutFd_ = _dup(_fileno(stdout));
            if (savedStdoutFd_ >= 0) {
                _dup2(_fileno(stderr), _fileno(stdout));
            }
#else
            savedStdoutFd_ = dup(STDOUT_FILENO);
            if (savedStdoutFd_ >= 0) {
                dup2(STDERR_FILENO, STDOUT_FILENO);
            }
#endif
        }
    }

    ~StdoutIsolationGuard() {
        std::cout.flush();
        std::fflush(stdout);
        if (redirectOsFd_ && savedStdoutFd_ >= 0) {
#ifdef _WIN32
            _dup2(savedStdoutFd_, _fileno(stdout));
            _close(savedStdoutFd_);
#else
            dup2(savedStdoutFd_, STDOUT_FILENO);
            close(savedStdoutFd_);
#endif
        }
        std::cout.rdbuf(savedCoutBuf_);
    }

    void WriteProtocolLine(const std::string& line) const {
        const std::string framed = line + "\n";
        if (redirectOsFd_ && savedStdoutFd_ >= 0) {
            const char* ptr = framed.data();
            std::size_t remaining = framed.size();
            while (remaining > 0) {
#ifdef _WIN32
                const int written = _write(savedStdoutFd_, ptr, static_cast<unsigned int>(remaining));
#else
                const ssize_t written = write(savedStdoutFd_, ptr, remaining);
#endif
                if (written <= 0) {
                    break;
                }
                ptr += written;
                remaining -= static_cast<std::size_t>(written);
            }
        }
    }

    StdoutIsolationGuard(const StdoutIsolationGuard&) = delete;
    StdoutIsolationGuard& operator=(const StdoutIsolationGuard&) = delete;

private:
    bool redirectOsFd_ = false;
    std::streambuf* savedCoutBuf_ = nullptr;
    int savedStdoutFd_ = -1;
};

constexpr std::size_t kMaxRequestBytes = 4U * 1024U * 1024U;
constexpr std::string_view kHeaderEnd = "\r\n\r\n";

std::string ToLower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return text;
}

std::string Trim(const std::string& text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

struct ParsedHttpRequest {
    bool valid = false;
    std::string method;
    std::string target;
    std::map<std::string, std::string> headers; // names in lower case
    std::string body;

    [[nodiscard]] std::string Header(const std::string& name) const {
        const auto it = headers.find(name);
        return it == headers.end() ? std::string{} : it->second;
    }
};

/// Parses the request line and headers. Repeated headers make the request invalid,
/// because two values for Host or Content-Length could be read in different ways.
ParsedHttpRequest ParseHttpHead(const std::string& head) {
    ParsedHttpRequest req;
    std::istringstream lines(head);
    std::string line;
    if (!std::getline(lines, line)) {
        return {};
    }
    std::istringstream requestLine(line);
    if (!(requestLine >> req.method >> req.target)) {
        return {};
    }
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto colon = line.find(':');
        if (colon == std::string::npos || colon == 0) {
            return {};
        }
        if (!req.headers.emplace(ToLower(line.substr(0, colon)), Trim(line.substr(colon + 1))).second) {
            return {};
        }
    }
    req.valid = true;
    return req;
}

/// Returns false when the value is not a plain decimal number within the request limit.
bool ParseContentLength(const std::string& text, std::size_t& length) {
    if (text.empty() || text.size() > 9 ||
        !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
        return false;
    }
    length = static_cast<std::size_t>(std::stoul(text));
    return length <= kMaxRequestBytes;
}

/// True for localhost, 127.0.0.1 and [::1], with or without a port.
bool IsLoopbackHost(const std::string& hostHeader) {
    std::string host = ToLower(hostHeader);
    const auto bracket = host.rfind(']');
    const auto colon = host.rfind(':');
    if (colon != std::string::npos && (bracket == std::string::npos || colon > bracket)) {
        host.resize(colon);
    }
    return host == "localhost" || host == "127.0.0.1" || host == "[::1]";
}

template <typename SocketT>
std::string ReadHttpRequest(SocketT client) {
    std::string raw;
    char buf[4096];
    std::size_t total = 0;

    while (raw.size() <= kMaxRequestBytes) {
        const auto n = recv(client, buf, sizeof(buf), 0);
        if (n <= 0) {
            break;
        }
        raw.append(buf, static_cast<std::size_t>(n));
        if (total == 0) {
            const auto headerEnd = raw.find(kHeaderEnd);
            if (headerEnd == std::string::npos) {
                continue;
            }
            std::size_t length = 0;
            const auto head = ParseHttpHead(raw.substr(0, headerEnd));
            if (!ParseContentLength(head.Header("content-length"), length)) {
                break; // HandleHttpRequest answers with the reason.
            }
            total = headerEnd + kHeaderEnd.size() + length;
        }
        if (raw.size() >= total) {
            break;
        }
    }
    return raw;
}

const char* StatusText(int statusCode) {
    switch (statusCode) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 411: return "Length Required";
    case 415: return "Unsupported Media Type";
    default: return "Internal Server Error";
    }
}

template <typename SocketT>
void SendHttpResponse(SocketT client, const McpServer::HttpReply& reply) {
    std::ostringstream http;
    http << "HTTP/1.1 " << reply.status << ' ' << StatusText(reply.status) << "\r\n"
         << "Content-Type: application/json\r\n"
         << "Content-Length: " << reply.body.size() << "\r\n"
         << "Connection: close\r\n\r\n"
         << reply.body;
    const std::string raw = http.str();
#ifdef MSG_NOSIGNAL
    constexpr int kSendFlags = MSG_NOSIGNAL; // A client that hangs up must not end the process.
#else
    constexpr int kSendFlags = 0;
#endif
    const char* ptr = raw.data();
    std::size_t remaining = raw.size();
    while (remaining > 0) {
        const auto sent = send(client, ptr, static_cast<int>(remaining), kSendFlags);
        if (sent <= 0) {
            break;
        }
        ptr += sent;
        remaining -= static_cast<std::size_t>(sent);
    }
}

using json = nlohmann::json;

/// Serializes without throwing when a kernel or system message is not valid UTF-8.
std::string Dump(const json& value) {
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string MakeError(const json& id, int code, const std::string& message) {
    return Dump(json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"error", {{"code", code}, {"message", message}}},
    });
}

std::string MakeResult(const json& id, const json& result) {
    return Dump(json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", result},
    });
}

std::string MakeToolContent(const json& id, const json& payload, bool isError = false) {
    return MakeResult(id, {
        {"isError", isError},
        {"content", json::array({{
            {"type", "text"},
            {"text", Dump(payload)},
        }})},
    });
}

/// Parses JSON and throws on malformed or very deeply nested text, which would
/// otherwise exhaust the stack in later recursive passes.
json ParseBounded(const std::string& text) {
    constexpr int kMaxDepth = 64;
    return json::parse(text, [](int depth, json::parse_event_t, json&) {
        if (depth > kMaxDepth) {
            throw std::runtime_error("JSON is nested too deeply");
        }
        return true;
    });
}

json Property(const char* type, const char* description) {
    return {{"type", type}, {"description", description}};
}

json ArrayOf(json items, const char* description) {
    return {{"type", "array"}, {"items", std::move(items)}, {"description", description}};
}

json ObjectSchema(json properties, json required = json::array()) {
    return {
        {"type", "object"},
        {"properties", std::move(properties)},
        {"required", std::move(required)},
    };
}

/// Every tool with its input schema. tools/list publishes it and tools/call checks
/// arguments against it, so the two cannot drift apart.
const json& ToolDefinitions() {
    static const json tools = [] {
        const json none = ObjectSchema(json::object());
        const json text = {{"type", "string"}};
        const json number = {{"type", "number"}};
        const json body = Property("string", "Body ID from cad_list_bodies (default body_1)");
        const json edges = ArrayOf(text, "Edge IDs from cad_query_edges");
        json origin = ArrayOf(number, "Corner position [x, y, z] in mm (default 0, 0, 0)");
        origin["minItems"] = 3;
        origin["maxItems"] = 3;
        const json rule = ObjectSchema(
            {
                {"name", Property("string", "Rule name (default: the target)")},
                {"target", Property("string", "Parameter that the rule sets")},
                {"expression", Property("string", "Formula, for example dx * 0.1")},
            },
            {"target", "expression"});

        json list = json::array();
        const auto add = [&list](const char* name, const char* description, const json& schema) {
            list.push_back({{"name", name}, {"description", description}, {"inputSchema", schema}});
        };
        add("cad_list_bodies", "List all bodies in the active CAD session", none);
        add("cad_query_faces",
            "Query stable face IDs, surface types, areas, normals, and centroids for a body",
            ObjectSchema({{"body_id", body}}));
        add("cad_query_edges", "Query stable edge IDs, lengths, and midpoints for a body",
            ObjectSchema({{"body_id", body}}));
        add("cad_add_box", "Create a parametric B-Rep box inside the safety gate",
            ObjectSchema({
                {"name", Property("string", "Feature name (default Box)")},
                {"dx", Property("number", "Size along X in mm (default 10)")},
                {"dy", Property("number", "Size along Y in mm (default 10)")},
                {"dz", Property("number", "Size along Z in mm (default 10)")},
                {"origin", origin},
            }));
        add("cad_add_cylinder", "Create a parametric B-Rep cylinder inside the safety gate",
            ObjectSchema({
                {"name", Property("string", "Feature name (default Cylinder)")},
                {"radius", Property("number", "Radius in mm (default 5)")},
                {"height", Property("number", "Height in mm (default 10)")},
            }));
        add("cad_push_pull_face", "Offset a planar face along its outward normal",
            ObjectSchema(
                {
                    {"body_id", body},
                    {"face_id", Property("string", "Face ID from cad_query_faces")},
                    {"offset", Property("number", "Distance in mm; negative values move inward")},
                },
                {"face_id", "offset"}));
        add("cad_fillet_edges",
            "Apply a fillet radius to one or more stable edge IDs (auto-rolls back if invalid)",
            ObjectSchema(
                {
                    {"body_id", body},
                    {"edge_ids", edges},
                    {"radius", Property("number", "Fillet radius in mm (default 1)")},
                },
                json::array({"edge_ids"})));
        add("cad_chamfer_edges", "Apply a chamfer distance to one or more stable edge IDs",
            ObjectSchema(
                {
                    {"body_id", body},
                    {"edge_ids", edges},
                    {"distance", Property("number", "Chamfer distance in mm (default 1)")},
                },
                json::array({"edge_ids"})));
        add("cad_set_parameter", "Update a feature parameter and rebuild the parametric tree",
            ObjectSchema(
                {
                    {"feature_id", Property("string", "Feature ID")},
                    {"param_name", Property("string", "Parameter name, for example dx")},
                    {"value", Property("number", "New value")},
                },
                {"feature_id", "param_name", "value"}));
        add("cad_undo", "Undo last OCAF transaction", none);
        add("cad_redo", "Redo previously undone OCAF transaction", none);
        add("mesh_assign_boundary",
            "Assign named CAD faces to a Gmsh 2D Physical Group boundary condition",
            ObjectSchema(
                {
                    {"group_name", Property("string", "Physical group name, for example FIXED")},
                    {"body_id", body},
                    {"face_ids", ArrayOf(text, "Face IDs from cad_query_faces")},
                },
                {"group_name", "face_ids"}));
        add("sim_get_summary", "Read the latest FEA/CFD simulation summary", none);
        add("automation_trade_study",
            "Run a parametric design-table sweep and log mass + estimated peak von Mises stress "
            "through ICommandSession",
            ObjectSchema(
                {
                    {"feature_id", Property("string", "Feature to vary")},
                    {"body_id", body},
                    {"param_name", Property("string", "Parameter to vary (default dz)")},
                    {"values", ArrayOf(number, "Values to try, in order")},
                    {"rules", ArrayOf(rule, "Formulas that set dependent parameters")},
                    {"density_kg_m3", Property("number", "Material density (default 2700)")},
                    {"load_n", Property("number", "Tip load in N (default 1000)")},
                },
                {"feature_id", "values"}));
        return list;
    }();
    return tools;
}

/// Checks a value against the schema keywords used in ToolDefinitions().
/// Returns an empty string when it fits, otherwise the reason.
std::string CheckAgainstSchema(const json& value, const json& schema, const std::string& where) {
    const std::string type = schema.at("type").get<std::string>();
    const bool fits = (type == "string" && value.is_string()) ||
                      (type == "number" && value.is_number()) ||
                      (type == "array" && value.is_array()) ||
                      (type == "object" && value.is_object());
    if (!fits) {
        return where + " must be " + (type == "array" || type == "object" ? "an " : "a ") + type;
    }
    if (type == "array") {
        if (value.size() < schema.value("minItems", std::size_t{0}) ||
            value.size() > schema.value("maxItems", value.size())) {
            return where + " has the wrong number of items";
        }
        for (std::size_t i = 0; i < value.size(); ++i) {
            const auto error = CheckAgainstSchema(
                value[i], schema.at("items"), where + "[" + std::to_string(i) + "]");
            if (!error.empty()) {
                return error;
            }
        }
    } else if (type == "object") {
        for (const auto& name : schema.at("required")) {
            if (!value.contains(name.get<std::string>())) {
                return where + "." + name.get<std::string>() + " is required";
            }
        }
        for (const auto& [name, propertySchema] : schema.at("properties").items()) {
            if (value.contains(name)) {
                const auto error = CheckAgainstSchema(value[name], propertySchema, where + "." + name);
                if (!error.empty()) {
                    return error;
                }
            }
        }
    }
    return {};
}

const char* SurfaceTypeName(kernel::FaceSurfaceType t) {
    switch (t) {
    case kernel::FaceSurfaceType::Plane: return "plane";
    case kernel::FaceSurfaceType::Cylinder: return "cylinder";
    case kernel::FaceSurfaceType::Cone: return "cone";
    case kernel::FaceSurfaceType::Sphere: return "sphere";
    case kernel::FaceSurfaceType::Torus: return "torus";
    case kernel::FaceSurfaceType::BSpline: return "bspline";
    case kernel::FaceSurfaceType::Bezier: return "bezier";
    case kernel::FaceSurfaceType::Other: return "other";
    }
    return "other";
}

} // namespace

McpServer::McpServer(
    document::ICommandSession& session,
    ViewportRefreshCallback onMutated)
    : session_(session),
      onMutated_(std::move(onMutated)) {}

std::string McpServer::BuildToolsListResponse(const std::string& idJson) const {
    const json id = json::parse(idJson);
    return MakeResult(id, {{"tools", ToolDefinitions()}});
}

std::string McpServer::HandleToolCall(
    const std::string& idJson,
    const std::string& name,
    const std::string& argsJson) {
    const json id = json::parse(idJson);
    const json args = argsJson.empty() ? json::object() : json::parse(argsJson);

    const auto& tools = ToolDefinitions();
    const auto tool = std::find_if(tools.begin(), tools.end(), [&name](const json& t) {
        return t.at("name").get<std::string>() == name;
    });
    if (tool == tools.end()) {
        return MakeError(id, -32602, "Unknown tool: " + name);
    }
    if (const auto error = CheckAgainstSchema(args, tool->at("inputSchema"), "arguments"); !error.empty()) {
        return MakeError(id, -32602, "Invalid tool arguments: " + error);
    }

    bool mutated = false;
    std::string response;

    {
        std::lock_guard<std::mutex> lock(mutex_);

        if (name == "cad_list_bodies") {
            json arr = json::array();
            for (const auto& b : session_.ListBodies()) {
                arr.push_back({
                    {"id", b.id},
                    {"name", b.name},
                    {"faceCount", b.faceCount},
                    {"edgeCount", b.edgeCount},
                    {"volume", b.volume},
                    {"bounds", {
                        {"min", {b.bounds.min.x, b.bounds.min.y, b.bounds.min.z}},
                        {"max", {b.bounds.max.x, b.bounds.max.y, b.bounds.max.z}},
                    }},
                });
            }
            response = MakeToolContent(id, {{"bodies", arr}});
        } else if (name == "cad_query_faces") {
            const std::string bodyId = args.value("body_id", "body_1");
            json arr = json::array();
            for (const auto& f : session_.ListFaces(bodyId)) {
                arr.push_back({
                    {"id", f.id},
                    {"index", f.currentIndex},
                    {"surfaceType", SurfaceTypeName(f.info.surfaceType)},
                    {"area", f.info.area},
                    {"centroid", {f.info.centroid.x, f.info.centroid.y, f.info.centroid.z}},
                    {"normal", {f.info.normal.x, f.info.normal.y, f.info.normal.z}},
                });
            }
            response = MakeToolContent(id, {{"body_id", bodyId}, {"faces", arr}});
        } else if (name == "cad_query_edges") {
            const std::string bodyId = args.value("body_id", "body_1");
            json arr = json::array();
            for (const auto& e : session_.ListEdges(bodyId)) {
                arr.push_back({
                    {"id", e.id},
                    {"index", e.currentIndex},
                    {"length", e.info.length},
                    {"midpoint", {e.info.midpoint.x, e.info.midpoint.y, e.info.midpoint.z}},
                });
            }
            response = MakeToolContent(id, {{"body_id", bodyId}, {"edges", arr}});
        } else if (name == "cad_add_box") {
            document::FeatureNode f;
            f.type = document::FeatureType::Box;
            f.name = args.value("name", "Box");
            f.parameters["dx"] = args.value("dx", 10.0);
            f.parameters["dy"] = args.value("dy", 10.0);
            f.parameters["dz"] = args.value("dz", 10.0);
            if (args.contains("origin") && args["origin"].is_array() && args["origin"].size() == 3) {
                f.origin = {args["origin"][0].get<double>(), args["origin"][1].get<double>(), args["origin"][2].get<double>()};
            }
            const auto res = session_.AddFeature(f);
            mutated = res.ok;
            response = MakeToolContent(id, {
                {"ok", res.ok},
                {"rolledBack", res.rolledBack},
                {"error", res.error},
                {"affectedBodies", res.affectedBodyIds},
            }, !res.ok);
        } else if (name == "cad_add_cylinder") {
            document::FeatureNode f;
            f.type = document::FeatureType::Cylinder;
            f.name = args.value("name", "Cylinder");
            f.parameters["radius"] = args.value("radius", 5.0);
            f.parameters["height"] = args.value("height", 10.0);
            const auto res = session_.AddFeature(f);
            mutated = res.ok;
            response = MakeToolContent(id, {
                {"ok", res.ok},
                {"rolledBack", res.rolledBack},
                {"error", res.error},
                {"affectedBodies", res.affectedBodyIds},
            }, !res.ok);
        } else if (name == "cad_push_pull_face") {
            const auto res = session_.PushPullFace(
                args.value("body_id", "body_1"),
                args.value("face_id", ""),
                args.value("offset", 0.0));
            mutated = res.ok;
            response = MakeToolContent(id, {
                {"ok", res.ok}, {"rolledBack", res.rolledBack}, {"error", res.error},
            }, !res.ok);
        } else if (name == "cad_fillet_edges") {
            std::vector<std::string> edgeIds;
            if (args.contains("edge_ids") && args["edge_ids"].is_array()) {
                edgeIds = args["edge_ids"].get<std::vector<std::string>>();
            }
            const auto res = session_.FilletEdges(
                args.value("body_id", "body_1"),
                edgeIds,
                args.value("radius", 1.0));
            mutated = res.ok;
            response = MakeToolContent(id, {
                {"ok", res.ok}, {"rolledBack", res.rolledBack}, {"error", res.error},
            }, !res.ok);
        } else if (name == "cad_chamfer_edges") {
            std::vector<std::string> edgeIds;
            if (args.contains("edge_ids") && args["edge_ids"].is_array()) {
                edgeIds = args["edge_ids"].get<std::vector<std::string>>();
            }
            const auto res = session_.ChamferEdges(
                args.value("body_id", "body_1"),
                edgeIds,
                args.value("distance", 1.0));
            mutated = res.ok;
            response = MakeToolContent(id, {
                {"ok", res.ok}, {"rolledBack", res.rolledBack}, {"error", res.error},
            }, !res.ok);
        } else if (name == "cad_set_parameter") {
            const auto res = session_.SetParameter(
                args.value("feature_id", ""),
                args.value("param_name", ""),
                args.value("value", 0.0));
            mutated = res.ok;
            response = MakeToolContent(id, {
                {"ok", res.ok}, {"rolledBack", res.rolledBack}, {"error", res.error},
            }, !res.ok);
        } else if (name == "cad_undo") {
            const auto res = session_.Undo();
            mutated = res.ok;
            response = MakeToolContent(id, {{"ok", res.ok}, {"error", res.error}}, !res.ok);
        } else if (name == "cad_redo") {
            const auto res = session_.Redo();
            mutated = res.ok;
            response = MakeToolContent(id, {{"ok", res.ok}, {"error", res.error}}, !res.ok);
        } else if (name == "mesh_assign_boundary") {
            BoundaryAssignment ba;
            ba.groupName = args.value("group_name", "");
            ba.bodyId = args.value("body_id", "body_1");
            if (args.contains("face_ids") && args["face_ids"].is_array()) {
                ba.faceIds = args["face_ids"].get<std::vector<std::string>>();
            }
            if (ba.groupName.empty()) {
                response = MakeToolContent(id, {{"ok", false}, {"error", "group_name is required"}}, true);
            } else {
                boundaries_[ba.groupName] = ba;
                response = MakeToolContent(id, {{"ok", true}, {"group_name", ba.groupName}, {"face_count", ba.faceIds.size()}});
            }
        } else if (name == "sim_get_summary") {
            response = MakeToolContent(id, {
                {"available", simSummary_.available},
                {"solver", simSummary_.solver},
                {"maxVonMisesMPa", simSummary_.maxVonMisesMPa},
                {"maxDisplacementMm", simSummary_.maxDisplacementMm},
                {"message", simSummary_.message},
            });
        } else if (name == "automation_trade_study") {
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
            mutated = !sweep.empty();
            response = MakeToolContent(id, {
                {"ok", allOk},
                {"feature_id", featureId},
                {"body_id", bodyId},
                {"points", arr},
            }, !allOk);
        }
    }

    if (mutated && onMutated_) {
        onMutated_();
    }
    return response;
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
        return MakeResult(id, {
            {"protocolVersion", "2025-03-26"},
            {"serverInfo", {{"name", "spark3d-mcp"}, {"version", SPARK3D_VERSION}}},
            {"capabilities", {{"tools", json::object()}}},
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
        const std::string argsJson = params.contains("arguments") ? Dump(params["arguments"]) : "{}";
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

McpServer::HttpReply McpServer::HandleHttpRequest(const std::string& rawRequest) {
    const auto headerEnd = rawRequest.find(kHeaderEnd);
    if (headerEnd == std::string::npos) {
        return {400, R"({"error":"Malformed HTTP request"})"};
    }
    const ParsedHttpRequest req = ParseHttpHead(rawRequest.substr(0, headerEnd));
    if (!req.valid) {
        return {400, R"({"error":"Malformed HTTP request"})"};
    }
    // Listening on loopback does not stop a web page in the user's own browser. Browsers
    // add Origin to cross-site POSTs, and a rebound DNS name shows up in Host.
    if (!IsLoopbackHost(req.Header("host"))) {
        return {403, R"({"error":"Host must be localhost"})"};
    }
    if (req.headers.count("origin") != 0) {
        return {403, R"({"error":"Requests from web pages are not accepted"})"};
    }
    if (req.target != "/mcp") {
        return {404, R"({"error":"Endpoint not found; use POST /mcp"})"};
    }
    if (req.method != "POST") {
        return {405, R"({"error":"Method not allowed; use POST /mcp"})"};
    }
    const std::string contentType = req.Header("content-type");
    if (ToLower(Trim(contentType.substr(0, contentType.find(';')))) != "application/json") {
        return {415, R"({"error":"Content-Type must be application/json"})"};
    }
    if (req.headers.count("content-length") == 0) {
        return {411, R"({"error":"Content-Length is required"})"};
    }
    std::size_t length = 0;
    const std::size_t bodyStart = headerEnd + kHeaderEnd.size();
    if (!ParseContentLength(req.Header("content-length"), length) ||
        rawRequest.size() - bodyStart < length) {
        return {400, R"({"error":"Request body is too large or incomplete"})"};
    }
    const std::string response = HandleJsonRpc(rawRequest.substr(bodyStart, length));
    if (response.empty()) {
        return {202, "{}"};
    }
    return {200, response};
}

bool McpServer::RunHttpServer(int port, std::atomic<bool>& stopFlag) {
#ifdef _WIN32
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return false;
    }
    using SocketT = SOCKET;
    constexpr SocketT kInvalidSock = INVALID_SOCKET;
    auto closeSock = [](SocketT s) { closesocket(s); };
#else
    using SocketT = int;
    constexpr SocketT kInvalidSock = -1;
    auto closeSock = [](SocketT s) { close(s); };
#endif

    SocketT listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSock == kInvalidSock) {
#ifdef _WIN32
        WSACleanup();
#endif
        return false;
    }

    int reuse = 1;
#ifdef _WIN32
    // On Windows SO_REUSEADDR would let another program take over the port.
    constexpr int kAddressOption = SO_EXCLUSIVEADDRUSE;
#else
    constexpr int kAddressOption = SO_REUSEADDR;
#endif
    setsockopt(listenSock, SOL_SOCKET, kAddressOption,
               reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<uint16_t>(port));

    if (bind(listenSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        listen(listenSock, 8) != 0) {
        closeSock(listenSock);
#ifdef _WIN32
        WSACleanup();
#endif
        return false;
    }

#ifdef _WIN32
    DWORD timeoutMs = 200;
    setsockopt(listenSock, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
#else
    timeval tv{};
    tv.tv_sec = 0;
    tv.tv_usec = 200000;
    setsockopt(listenSock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif

    while (!stopFlag.load()) {
        SocketT client = accept(listenSock, nullptr, nullptr);
        if (client == kInvalidSock) {
            continue;
        }
        SendHttpResponse(client, HandleHttpRequest(ReadHttpRequest(client)));
        closeSock(client);
    }

    closeSock(listenSock);
#ifdef _WIN32
    WSACleanup();
#endif
    return true;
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
