#pragma once

#include "spark3d/bim/scene_model.hpp"

#include <nlohmann/json.hpp>

#include <functional>
#include <map>
#include <string>

// Private to core/bim: the tools that the MCP server offers. Each has an entry in ToolList and a function in one of the tables.
namespace spark3d::bim::mcp {

using nlohmann::json;

/// What an assistant asked for
struct ToolCall {
    const json& id; // Of the request, for the answer
    const json& args;
    BimViewerSession& session;
};

/// The functions of some tools, by the name of each. They return the whole answer as text.
using ToolTable = std::map<std::string, std::string (*)(const ToolCall&), std::less<>>;

[[nodiscard]] const ToolTable& LookingTools();
[[nodiscard]] const ToolTable& EditingTools();
[[nodiscard]] const ToolTable& CheckingTools();
[[nodiscard]] const ToolTable& FileTools();

/// The names of all tools, what they do, and what they need
[[nodiscard]] json ToolList();

[[nodiscard]] json MakeError(const json& id, int code, const std::string& message);
[[nodiscard]] json MakeToolResult(const json& id, const std::string& text, bool isError = false);

} // namespace spark3d::bim::mcp
