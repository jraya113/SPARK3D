#pragma once

#include <nlohmann/json.hpp>

#include <string>

namespace spark3d::services::mcp {

using json = nlohmann::json;

/// Serializes without throwing when a kernel or system message is not valid UTF-8.
[[nodiscard]] std::string Dump(const json& value);

[[nodiscard]] std::string MakeError(const json& id, int code, const std::string& message);

[[nodiscard]] std::string MakeResult(const json& id, const json& result);

/// Parses JSON and throws on malformed or very deeply nested text, which would
/// otherwise exhaust the stack in later recursive passes.
[[nodiscard]] json ParseBounded(const std::string& text);

} // namespace spark3d::services::mcp
