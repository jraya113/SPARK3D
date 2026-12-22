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

/// Thread-safe JSON-RPC 2.0 Model Context Protocol (MCP) server wrapping ICommandSession.
/// Supports stdio transport and Streamable HTTP transport (POST /mcp).
class McpServer {
public:
    using ViewportRefreshCallback = std::function<void()>;

    explicit McpServer(
        document::ICommandSession& session,
        ViewportRefreshCallback onMutated = {});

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

    /// Starts a minimal single-threaded Streamable HTTP endpoint (POST /mcp) on localhost:port.
    /// Returns false if socket bind fails. Stops when `stopFlag` becomes true.
    bool RunHttpServer(int port, std::atomic<bool>& stopFlag);

    /// Inspection helpers for assigned Gmsh boundaries & latest simulation summary.
    [[nodiscard]] std::vector<BoundaryAssignment> GetBoundaries() const;
    void SetSimulationSummary(const SimulationSummary& summary);
    [[nodiscard]] SimulationSummary GetSimulationSummary() const;

private:
    std::string BuildToolsListResponse(const std::string& idJson) const;
    std::string DispatchRequest(
        const std::string& idJson, const std::string& method, const std::string& paramsJson);
    std::string HandleToolCall(const std::string& idJson, const std::string& name, const std::string& argsJson);

    document::ICommandSession& session_;
    ViewportRefreshCallback onMutated_;
    mutable std::mutex mutex_;
    std::map<std::string, BoundaryAssignment> boundaries_;
    SimulationSummary simSummary_{};
};

} // namespace spark3d::services::mcp
