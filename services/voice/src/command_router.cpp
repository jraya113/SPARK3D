#include "spark3d/services/voice/command_router.hpp"

#include <algorithm>
#include <cctype>
#include <regex>

namespace spark3d::services::voice {

namespace {

std::string Normalize(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    bool lastSpace = true;
    for (unsigned char ch : input) {
        if (std::isalnum(ch) || ch == '.' || ch == '-') {
            out.push_back(static_cast<char>(std::tolower(ch)));
            lastSpace = false;
        } else if (!lastSpace) {
            out.push_back(' ');
            lastSpace = true;
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

bool ExtractNumber(const std::string& text, double& outValue) {
    const std::regex numRe(R"re((-?\d+(?:\.\d+)?))re");
    std::smatch m;
    if (std::regex_search(text, m, numRe)) {
        try {
            outValue = std::stod(m[1].str());
            return true;
        } catch (...) {
        }
    }
    return false;
}

} // namespace

RoutedCommand CommandRouter::Route(const std::string& transcript) {
    RoutedCommand cmd;
    cmd.rawTranscript = transcript;
    cmd.normalized = Normalize(transcript);
    const std::string& s = cmd.normalized;

    auto fast = [&](LocalAction act, const char* summary, double val = 0.0) -> RoutedCommand {
        cmd.tier = RouteTier::FastPathLocal;
        cmd.action = act;
        cmd.numericValue = val;
        cmd.summary = summary;
        return cmd;
    };

    // Multi-step cues ("and then", "after that", "create ... and ...") always route to AI/MCP.
    const bool isMultiStep =
        (s.find(" and then ") != std::string::npos) ||
        (s.find(" after that ") != std::string::npos) ||
        (s.find(" then ") != std::string::npos) ||
        (s.find(" and run ") != std::string::npos) ||
        (s.find(" analyze ") != std::string::npos) ||
        (s.find(" simulate ") != std::string::npos) ||
        (s.find(" mesh ") != std::string::npos) ||
        (s.find(" optimize ") != std::string::npos);

    if (isMultiStep) {
        cmd.tier = RouteTier::AiMcpAgent;
        cmd.summary = "Multi-step request routed to AI/MCP agent";
        return cmd;
    }

    // Tier 1 deterministic fast-path commands
    if (s == "undo" || s == "undo last") return fast(LocalAction::Undo, "Undo");
    if (s == "redo" || s == "redo last") return fast(LocalAction::Redo, "Redo");
    if (s == "fit" || s == "fit all" || s == "zoom to fit") return fast(LocalAction::FitAll, "Fit camera to model");

    if (s.find("top view") != std::string::npos || s == "top") return fast(LocalAction::ViewTop, "Top view");
    if (s.find("front view") != std::string::npos || s == "front") return fast(LocalAction::ViewFront, "Front view");
    if (s.find("right view") != std::string::npos) return fast(LocalAction::ViewRight, "Right view");
    if (s.find("left view") != std::string::npos) return fast(LocalAction::ViewLeft, "Left view");
    if (s.find("back view") != std::string::npos) return fast(LocalAction::ViewBack, "Back view");
    if (s.find("bottom view") != std::string::npos) return fast(LocalAction::ViewBottom, "Bottom view");
    if (s.find("isometric") != std::string::npos || s == "iso view" || s == "iso") return fast(LocalAction::ViewIso, "Isometric view");

    if (s.find("tablet mode") != std::string::npos || s.find("shapr") != std::string::npos) {
        return fast(LocalAction::SwitchTabletMode, "Switch to Tablet Mode");
    }
    if (s.find("desktop mode") != std::string::npos || s.find("inventor") != std::string::npos) {
        return fast(LocalAction::SwitchDesktopMode, "Switch to Desktop Mode");
    }
    if (s.find("wireframe") != std::string::npos) return fast(LocalAction::ToggleWireframe, "Wireframe display mode");
    if (s.find("shaded") != std::string::npos) return fast(LocalAction::ToggleShaded, "Shaded display mode");

    double num = 0.0;
    if (s.find("fillet") != std::string::npos && ExtractNumber(s, num)) {
        return fast(LocalAction::FilletEdge, "Fillet selected edge", num);
    }
    if (s.find("chamfer") != std::string::npos && ExtractNumber(s, num)) {
        return fast(LocalAction::ChamferEdge, "Chamfer selected edge", num);
    }
    if ((s.find("push") != std::string::npos || s.find("pull") != std::string::npos) &&
        ExtractNumber(s, num)) {
        if (s.find("pull") != std::string::npos && num > 0.0) {
            num = -num;
        }
        return fast(LocalAction::PushPullFace, "Push/Pull selected face", num);
    }
    if (s == "add box" || s == "create box") return fast(LocalAction::AddBox, "Add box primitive");
    if (s == "add cylinder" || s == "create cylinder") return fast(LocalAction::AddCylinder, "Add cylinder primitive");

    // Default fallback -> Tier 2 AI/MCP layer
    cmd.tier = RouteTier::AiMcpAgent;
    cmd.summary = "Natural-language request routed to AI/MCP agent";
    return cmd;
}

} // namespace spark3d::services::voice
