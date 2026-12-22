#include "spark3d/services/mcp/mcp_server.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/services/automation/rule_engine.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <sstream>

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

struct ParsedHttpRequest {
    bool valid = false;
    std::string method;
    std::string target;
    std::string body;
};

std::size_t ParseContentLength(const std::string& headers) {
    std::istringstream iss(headers);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        std::string key = line.substr(0, colon);
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (key == "content-length") {
            try {
                return static_cast<std::size_t>(std::stoull(line.substr(colon + 1)));
            } catch (...) {
                return 0;
            }
        }
    }
    return 0;
}

template <typename SocketT>
ParsedHttpRequest ReadHttpRequest(SocketT client) {
    constexpr std::size_t kMaxRequestBytes = 4U * 1024U * 1024U;
    std::string raw;
    char buf[4096];
    std::size_t headerEnd = std::string::npos;
    std::size_t contentLength = 0;

    while (raw.size() < kMaxRequestBytes) {
        const auto n = recv(client, buf, sizeof(buf), 0);
        if (n <= 0) {
            break;
        }
        raw.append(buf, static_cast<std::size_t>(n));
        if (headerEnd == std::string::npos) {
            headerEnd = raw.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                contentLength = ParseContentLength(raw.substr(0, headerEnd));
                if (headerEnd + 4 + contentLength > kMaxRequestBytes) {
                    return {};
                }
            }
        }
        if (headerEnd != std::string::npos && raw.size() >= headerEnd + 4 + contentLength) {
            break;
        }
    }

    if (headerEnd == std::string::npos) {
        return {};
    }

    const std::string headerBlock = raw.substr(0, headerEnd);
    const auto firstEol = headerBlock.find("\r\n");
    const std::string reqLine = (firstEol == std::string::npos) ? headerBlock : headerBlock.substr(0, firstEol);
    std::istringstream rl(reqLine);
    ParsedHttpRequest req;
    if (!(rl >> req.method >> req.target)) {
        return {};
    }
    const std::size_t bodyStart = headerEnd + 4;
    if (bodyStart <= raw.size()) {
        req.body = raw.substr(bodyStart, contentLength > 0 ? contentLength : raw.size() - bodyStart);
    }
    req.valid = true;
    return req;
}

template <typename SocketT>
void SendHttpResponse(SocketT client, int statusCode, const char* statusText, const std::string& body) {
    std::ostringstream http;
    http << "HTTP/1.1 " << statusCode << ' ' << statusText << "\r\n"
         << "Content-Type: application/json\r\n"
         << "Content-Length: " << body.size() << "\r\n"
         << "Connection: close\r\n\r\n"
         << body;
    const std::string raw = http.str();
    const char* ptr = raw.data();
    std::size_t remaining = raw.size();
    while (remaining > 0) {
        const auto sent = send(client, ptr, static_cast<int>(remaining), 0);
        if (sent <= 0) {
            break;
        }
        ptr += sent;
        remaining -= static_cast<std::size_t>(sent);
    }
}

using json = nlohmann::json;

std::string MakeError(const json& id, int code, const std::string& message) {
    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"error", {{"code", code}, {"message", message}}},
    }.dump();
}

std::string MakeResult(const json& id, const json& result) {
    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", result},
    }.dump();
}

std::string MakeToolContent(const json& id, const json& payload, bool isError = false) {
    return MakeResult(id, {
        {"isError", isError},
        {"content", json::array({{
            {"type", "text"},
            {"text", payload.dump()},
        }})},
    });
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
    const json tools = json::array({
        {{"name", "cad_list_bodies"}, {"description", "List all bodies in the active CAD session"}},
        {{"name", "cad_query_faces"}, {"description", "Query stable face IDs, surface types, areas, normals, and centroids for a body"}},
        {{"name", "cad_query_edges"}, {"description", "Query stable edge IDs, lengths, and midpoints for a body"}},
        {{"name", "cad_add_box"}, {"description", "Create a parametric B-Rep box inside the safety gate"}},
        {{"name", "cad_add_cylinder"}, {"description", "Create a parametric B-Rep cylinder inside the safety gate"}},
        {{"name", "cad_push_pull_face"}, {"description", "Offset a planar face along its outward normal"}},
        {{"name", "cad_fillet_edges"}, {"description", "Apply a fillet radius to one or more stable edge IDs (auto-rolls back if invalid)"}},
        {{"name", "cad_chamfer_edges"}, {"description", "Apply a chamfer distance to one or more stable edge IDs"}},
        {{"name", "cad_set_parameter"}, {"description", "Update a feature parameter and rebuild the parametric tree"}},
        {{"name", "cad_undo"}, {"description", "Undo last OCAF transaction"}},
        {{"name", "cad_redo"}, {"description", "Redo previously undone OCAF transaction"}},
        {{"name", "mesh_assign_boundary"}, {"description", "Assign named CAD faces to a Gmsh 2D Physical Group boundary condition"}},
        {{"name", "sim_get_summary"}, {"description", "Read the latest FEA/CFD simulation summary"}},
        {{"name", "automation_trade_study"}, {"description", "Run a parametric design-table sweep and log mass + estimated peak von Mises stress through ICommandSession"}},
    });
    return MakeResult(id, {{"tools", tools}});
}

std::string McpServer::HandleToolCall(
    const std::string& idJson,
    const std::string& name,
    const std::string& argsJson) {
    const json id = json::parse(idJson);
    const json args = argsJson.empty() ? json::object() : json::parse(argsJson, nullptr, false);
    if (args.is_discarded()) {
        return MakeError(id, -32602, "Invalid tool arguments JSON");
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
            mutated = allOk;
            response = MakeToolContent(id, {
                {"ok", allOk},
                {"feature_id", featureId},
                {"body_id", bodyId},
                {"points", arr},
            }, !allOk);
        } else {
            response = MakeError(id, -32601, "Unknown tool: " + name);
        }
    }

    if (mutated && onMutated_) {
        onMutated_();
    }
    return response;
}

std::string McpServer::HandleJsonRpc(const std::string& requestJson) {
    const json req = json::parse(requestJson, nullptr, false);
    if (req.is_discarded() || !req.is_object()) {
        return MakeError(nullptr, -32700, "Parse error");
    }
    const bool hasId = req.contains("id");
    const json id = hasId ? req["id"] : json(nullptr);

    if (req.value("jsonrpc", "") != "2.0" || !req.contains("method") || !req["method"].is_string()) {
        return MakeError(id, -32600, "Invalid JSON-RPC 2.0 request");
    }

    const std::string method = req["method"].get<std::string>();
    if (!hasId) {
        // Notification — no response per JSON-RPC 2.0 spec.
        return {};
    }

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
        return BuildToolsListResponse(id.dump());
    }
    if (method == "tools/call") {
        if (!req.contains("params") || !req["params"].is_object()) {
            return MakeError(id, -32602, "Missing params object for tools/call");
        }
        const auto& params = req["params"];
        const std::string name = params.value("name", "");
        const std::string argsJson = params.contains("arguments") ? params["arguments"].dump() : "{}";
        return HandleToolCall(id.dump(), name, argsJson);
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
    setsockopt(listenSock, SOL_SOCKET, SO_REUSEADDR,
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
        const ParsedHttpRequest req = ReadHttpRequest(client);
        if (!req.valid) {
            SendHttpResponse(client, 400, "Bad Request",
                             R"({"error":"Malformed HTTP request"})");
        } else if (req.target != "/mcp") {
            SendHttpResponse(client, 404, "Not Found",
                             R"({"error":"Endpoint not found; use POST /mcp"})");
        } else if (req.method != "POST") {
            SendHttpResponse(client, 405, "Method Not Allowed",
                             R"({"error":"Method not allowed; use POST /mcp"})");
        } else {
            const std::string respJson = HandleJsonRpc(req.body);
            if (respJson.empty()) {
                SendHttpResponse(client, 202, "Accepted", "{}");
            } else {
                SendHttpResponse(client, 200, "OK", respJson);
            }
        }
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
