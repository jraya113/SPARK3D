#pragma once

#include <nlohmann/json_fwd.hpp>

namespace spark3d::services::mcp {

/// Small language models fill in every field of a tool, also those that they have nothing for. Leaves out the optional
/// ones that hold null, or something empty that the schema does not allow there.
[[nodiscard]] nlohmann::json WithoutEmptyOptions(nlohmann::json arguments, const nlohmann::json& schema);

} // namespace spark3d::services::mcp
