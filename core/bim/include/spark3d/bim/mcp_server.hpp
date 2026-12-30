#pragma once

#include "spark3d/bim/scene_model.hpp"

#include <iosfwd>
#include <string>

namespace spark3d::bim {

/// Pure headless C++20 Model Context Protocol (MCP) JSON-RPC 2.0 server (zero Qt).
/// Exposes SPARK3D-BIM directly to AI agents (Claude, Gemini, Antigravity, Cursor)
/// over stdio without ever polluting stdout with non-JSON logs.
class BimMcpServer {
public:
    explicit BimMcpServer(BimViewerSession session = BimViewerSession());

    /// Handles a single JSON-RPC 2.0 request line and returns a JSON-RPC response string.
    /// Returns an empty string for JSON-RPC notifications (requests without an "id").
    [[nodiscard]] std::string HandleJsonLine(const std::string& jsonLine);

    /// Runs the blocking stdio JSON-RPC loop until EOF.
    void RunStdioLoop(std::istream& in, std::ostream& out);

    [[nodiscard]] BimViewerSession& Session() noexcept { return session_; }
    [[nodiscard]] const BimViewerSession& Session() const noexcept { return session_; }

private:
    BimViewerSession session_;
};

} // namespace spark3d::bim
