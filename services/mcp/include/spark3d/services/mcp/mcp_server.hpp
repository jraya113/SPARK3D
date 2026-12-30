#pragma once

#include "spark3d/document/command_session.hpp"

#include <atomic>
#include <functional>
#include <iosfwd>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace spark3d::services::mcp {

struct BoundaryAssignment {
    std::string groupName;
    std::string bodyId;
    std::vector<std::string> faceIds;
};

struct SimulationSummary {
    bool available = false;
    std::string solver;
    double maxVonMisesMPa = 0.0;
    double maxDisplacementMm = 0.0;
    std::string message;
};

/// What a tool gives back to the assistant.
struct ToolAnswer {
    bool ok = true;
    std::string text;      // JSON or plain words
    std::string pngBase64; // A picture, if there is one
};

/// A tool that the program around the server adds, because it needs more than the document.
struct ExtraTool {
    std::string name;
    std::string description;
    std::string schema; // JSON schema of the arguments
    bool changes = false;
    /// Gets the arguments as JSON text that fits the schema. Runs on the thread of the request.
    std::function<ToolAnswer(const std::string& arguments)> run;
};

/// Thread-safe JSON-RPC 2.0 Model Context Protocol (MCP) server for one document. Its tools are
/// the commands of automation::ModelApi, some for simulation, and those added with AddTool.
/// Supports stdio transport and Streamable HTTP transport (POST /mcp).
class McpServer {
public:
    using ViewportRefreshCallback = std::function<void()>;

    explicit McpServer(
        document::ICommandSession& session,
        ViewportRefreshCallback onMutated = {});

    /// The members below have to be set before the first request.

    void AddTool(ExtraTool tool);
    /// Runs every use of the document through `run`, for a document that belongs to another
    /// thread. `run` returns false when it did not run the action, because the program is closing.
    void SetDocumentThread(std::function<bool(const std::function<void()>& action)> run);
    /// Asked before each change. Text in the answer refuses the change and tells the assistant why.
    void SetChangeGate(std::function<std::string()> gate);
    /// Told the name that a program gives itself when it connects. Any program can use any name.
    void SetClientLog(std::function<void(const std::string& name)> log);
    /// Told about every tool call before it is carried out or refused.
    void SetCallStart(std::function<void(const std::string& tool)> start);
    /// Told about every tool call that was carried out or refused.
    void SetCallLog(std::function<void(const std::string& tool, bool ok, const std::string& error)> log);

    /// Handles a single JSON-RPC 2.0 request string (thread-safe).
    /// Returns serialized JSON-RPC 2.0 response string (empty for notifications).
    [[nodiscard]] std::string HandleJsonRpc(const std::string& requestJson);

    /// Runs blocking stdio JSON-RPC loop (line-delimited JSON) until EOF or stopFlag.
    /// Isolates OS fd 1 / std::cout onto stderr and redirects OCCT diagnostics to stderr
    /// so library warnings can never corrupt JSON-RPC framing on stdout.
    void RunStdioLoop(std::atomic<bool>* stopFlag = nullptr);

    /// Runs the JSON-RPC loop against arbitrary input/output streams while isolating
    /// std::cout and OCCT stdout diagnostics onto stderr (useful for unit testing).
    void RunStreamLoop(
        std::istream& in,
        std::ostream& out,
        std::atomic<bool>* stopFlag = nullptr);

    struct HttpReply {
        int status = 200;
        std::string body;
    };

    /// Answers one complete HTTP request (request line, headers and body). Only POST /mcp with a
    /// JSON body is accepted, and only from programs on this computer: a Host other than
    /// localhost, or any Origin header (sent by web pages), is refused with 403.
    [[nodiscard]] HttpReply HandleHttpRequest(const std::string& rawRequest);

    /// Runs a minimal single-threaded Streamable HTTP endpoint (POST /mcp) on localhost:port until
    /// `stopFlag` becomes true. Returns false at once when the port is taken. Port 0 takes a free
    /// one. `onListening` gets the port as soon as programs can connect.
    bool RunHttpServer(int port, std::atomic<bool>& stopFlag, const std::function<void(int port)>& onListening = {});

    /// Inspection helpers for assigned Gmsh boundaries & latest simulation summary.
    [[nodiscard]] std::vector<BoundaryAssignment> GetBoundaries() const;
    void SetSimulationSummary(const SimulationSummary& summary);
    [[nodiscard]] SimulationSummary GetSimulationSummary() const;

private:
    std::string BuildToolsListResponse(const std::string& idJson) const;
    std::string DispatchRequest(
        const std::string& idJson, const std::string& method, const std::string& paramsJson);
    std::string HandleToolCall(const std::string& idJson, const std::string& name, const std::string& argsJson);
    /// Carries out a tool that works on the document. Sets `changed` when the document did.
    ToolAnswer UseDocument(const std::string& name, const std::string& argsJson, bool& changed);

    document::ICommandSession& session_;
    ViewportRefreshCallback onMutated_;
    std::vector<ExtraTool> extraTools_;
    std::function<bool(const std::function<void()>&)> documentThread_;
    std::function<std::string()> changeGate_;
    std::function<void(const std::string&)> clientLog_;
    std::function<void(const std::string&)> callStart_;
    std::function<void(const std::string&, bool, const std::string&)> callLog_;
    mutable std::mutex mutex_;
    std::map<std::string, BoundaryAssignment> boundaries_;
    SimulationSummary simSummary_{};
};

} // namespace spark3d::services::mcp
