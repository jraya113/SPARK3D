#include "spark3d/services/mcp/mcp_server.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/services/automation/rule_engine.hpp"
#include "tool_arguments.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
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
#include <poll.h>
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
        if (redirectOsFd_) {
            // Without a copy, the output was not redirected and still goes where it should.
#ifdef _WIN32
            const int out = savedStdoutFd_ >= 0 ? savedStdoutFd_ : _fileno(stdout);
#else
            const int out = savedStdoutFd_ >= 0 ? savedStdoutFd_ : STDOUT_FILENO;
#endif
            const char* ptr = framed.data();
            std::size_t remaining = framed.size();
            while (remaining > 0) {
#ifdef _WIN32
                const int written = _write(out, ptr, static_cast<unsigned int>(remaining));
#else
                const ssize_t written = write(out, ptr, remaining);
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
constexpr std::chrono::seconds kLongestRequest{5}; // They come from this computer.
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
    // The time limit of the socket starts again with every byte, so the whole request has one too.
    const auto deadline = std::chrono::steady_clock::now() + kLongestRequest;

    while (raw.size() <= kMaxRequestBytes && std::chrono::steady_clock::now() < deadline) {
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

struct ToolDefinition {
    std::string name;
    std::string description;
    json schema;
    bool changes = false;
};

/// The tools for simulation and series of sizes, which scripts do not have.
std::vector<ToolDefinition> SimulationTools() {
    const json text = {{"type", "string"}};
    const json number = {{"type", "number"}};
    const json body = Property("string", "Body ID from list_bodies (default body_1)");
    const json rule = ObjectSchema(
        {
            {"name", Property("string", "Rule name (default: the target)")},
            {"target", Property("string", "Parameter that the rule sets")},
            {"expression", Property("string", "Formula, for example dx * 0.1")},
        },
        {"target", "expression"});
    json values = ArrayOf(number, "Values to try, in order. At most 200, because SPARK3D waits until all are done");
    values["maxItems"] = 200;
    return {
        {"mesh_assign_boundary", "Assign named CAD faces to a Gmsh 2D Physical Group boundary condition",
         ObjectSchema(
             {
                 {"group_name", Property("string", "Physical group name, for example FIXED")},
                 {"body_id", body},
                 {"face_ids", ArrayOf(text, "Face IDs from list_faces")},
             },
             {"group_name", "face_ids"})},
        {"sim_get_summary", "Read the latest FEA/CFD simulation summary", ObjectSchema(json::object())},
        {"automation_trade_study",
         "Give a parameter of a feature several values in turn, and report the volume, mass and estimated peak von "
         "Mises stress for each. The last value stays",
         ObjectSchema(
             {
                 {"feature_id", Property("string", "Feature to vary")},
                 {"body_id", body},
                 {"param_name", Property("string", "Parameter to vary (default dz)")},
                 {"values", values},
                 {"rules", ArrayOf(rule, "Formulas that set dependent parameters")},
                 {"density_kg_m3", Property("number", "Material density (default 2700)")},
                 {"load_n", Property("number", "Tip load in N (default 1000)")},
             },
             {"feature_id", "values"}),
         true},
    };
}

/// tools/list publishes these and tools/call checks arguments against them, so the two cannot
/// drift apart.
const std::vector<ToolDefinition>& BuiltInTools() {
    static const std::vector<ToolDefinition> tools = [] {
        std::vector<ToolDefinition> list;
        for (const auto& command : automation::ModelApi::Commands()) {
            list.push_back({command.name, command.description, json::parse(command.schema), command.changes});
        }
        for (auto& tool : SimulationTools()) {
            list.push_back(std::move(tool));
        }
        return list;
    }();
    return tools;
}

constexpr const char* kInstructions =
    "SPARK3D is a parametric CAD program, and these tools work on the part that is open in it. Lengths are in mm and "
    "angles in degrees. Call list_features and list_bodies first. A part is a list of features: a Sketch, an "
    "ExtrudeSketch of it, a Hole in a face, a Fillet of edges and so on. list_feature_types says what each kind takes. "
    "Use parameters of the part (set_parameters) and formulas for sizes that belong together, so that the person can "
    "change them later. IDs of faces and edges can change after a change to the part, so list them again. Each change "
    "is one step that undo takes back. For a task with several changes, call begin_job first and end_job last if there are "
    "such tools, so that one undo takes back all of it. When a change fails, the part stays as it was and the error says why. When there "
    "are tools for files and drawings: save the part before make_drawing, look at every sheet before export_drawing, and "
    "use show_document to go back to the part, because a drawing is a document of its own. Never replace a file unless "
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

/// Checks a value against the schema keywords that the tools use.
/// Returns an empty string when it fits, otherwise the reason.
std::string CheckAgainstSchema(const json& value, const json& schema, const std::string& where) {
    if (!schema.contains("type")) {
        return {};
    }
    const std::string type = schema.at("type").get<std::string>();
    const bool fits = (type == "string" && value.is_string()) ||
                      (type == "number" && value.is_number()) ||
                      (type == "integer" && value.is_number_integer()) ||
                      (type == "boolean" && value.is_boolean()) ||
                      (type == "array" && value.is_array()) ||
                      (type == "object" && value.is_object());
    if (!fits) {
        return where + " must be " + (type == "array" || type == "object" || type == "integer" ? "an " : "a ") + type;
    }
    if (schema.contains("enum") && std::find(schema["enum"].begin(), schema["enum"].end(), value) == schema["enum"].end()) {
        return where + " must be one of " + Dump(schema["enum"]);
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
        for (const auto& name : schema.value("required", json::array())) {
            if (!value.contains(name.get<std::string>())) {
                return where + "." + name.get<std::string>() + " is required";
            }
        }
        const json properties = schema.value("properties", json::object());
        for (const auto& [name, propertySchema] : properties.items()) {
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
                reason = "SPARK3D has stopped the connection";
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
            answer = {false, "SPARK3D has stopped the connection", {}};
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

bool McpServer::RunHttpServer(int port, std::atomic<bool>& stopFlag, const std::function<void(int port)>& onListening) {
    if (port < 0 || port > 65535) {
        return false; // Otherwise it would listen on another port than the one asked for.
    }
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

    // A client that sends nothing must not block the others for long.
    const auto setTimeout = [](SocketT s, int milliseconds) {
#ifdef _WIN32
        const DWORD value = static_cast<DWORD>(milliseconds);
#else
        const timeval value{milliseconds / 1000, (milliseconds % 1000) * 1000};
#endif
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&value), sizeof(value));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&value), sizeof(value));
    };
    if (onListening) {
        sockaddr_in bound{};
        socklen_t length = sizeof(bound);
        getsockname(listenSock, reinterpret_cast<sockaddr*>(&bound), &length);
        onListening(ntohs(bound.sin_port));
    }

    while (!stopFlag.load()) {
        // On Windows a receive timeout does not end accept(), so wait for a client first.
        constexpr int kWaitMs = 200;
#ifdef _WIN32
        fd_set waiting;
        FD_ZERO(&waiting);
        FD_SET(listenSock, &waiting);
        const timeval interval{0, kWaitMs * 1000};
        const int ready = select(0, &waiting, nullptr, nullptr, &interval);
#else
        pollfd waiting{listenSock, POLLIN, 0}; // select() takes no numbers above 1023.
        const int ready = poll(&waiting, 1, kWaitMs);
#endif
        if (ready <= 0) {
            continue;
        }
        SocketT client = accept(listenSock, nullptr, nullptr);
        if (client == kInvalidSock) {
            continue;
        }
        setTimeout(client, 2000);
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
