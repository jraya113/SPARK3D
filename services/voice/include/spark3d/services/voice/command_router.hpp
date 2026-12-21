#pragma once

#include <string>

namespace spark3d::services::voice {

enum class RouteTier {
    FastPathLocal,   // Deterministic local CAD / viewport command (zero LLM latency)
    AiMcpAgent,      // Complex multi-step natural-language request -> AI / MCP layer
};

enum class LocalAction {
    None,
    Undo,
    Redo,
    FitAll,
    ViewTop,
    ViewFront,
    ViewRight,
    ViewLeft,
    ViewBack,
    ViewBottom,
    ViewIso,
    SwitchDesktopMode,
    SwitchTabletMode,
    ToggleWireframe,
    ToggleShaded,
    FilletEdge,
    ChamferEdge,
    PushPullFace,
    AddBox,
    AddCylinder,
};

struct RoutedCommand {
    RouteTier tier = RouteTier::AiMcpAgent;
    LocalAction action = LocalAction::None;
    double numericValue = 0.0; // e.g. fillet radius, push/pull offset in mm
    std::string rawTranscript;
    std::string normalized;
    std::string summary;
};

/// Two-tier voice Command Router:
/// - Tier 1 (FastPathLocal): matches deterministic CAD & viewport intents locally
///   ("undo", "redo", "fit all", "top view", "fillet 2 mm", "push 5 mm", "tablet mode", etc.)
/// - Tier 2 (AiMcpAgent): forwards complex multi-step natural-language requests to /services/ai + /services/mcp.
class CommandRouter {
public:
    [[nodiscard]] static RoutedCommand Route(const std::string& transcript);
};

} // namespace spark3d::services::voice
