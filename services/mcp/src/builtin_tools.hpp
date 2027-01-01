#pragma once

#include "json_rpc.hpp"

#include <string>
#include <vector>

namespace spark3d::services::mcp {

struct ToolDefinition {
    std::string name;
    std::string description;
    json schema;
    bool changes = false;
};

/// tools/list publishes these and tools/call checks arguments against them, so the two cannot
/// drift apart.
[[nodiscard]] const std::vector<ToolDefinition>& BuiltInTools();

/// Checks a value against the schema keywords that the tools use.
/// Returns an empty string when it fits, otherwise the reason.
[[nodiscard]] std::string CheckAgainstSchema(const json& value, const json& schema, const std::string& where);

} // namespace spark3d::services::mcp
