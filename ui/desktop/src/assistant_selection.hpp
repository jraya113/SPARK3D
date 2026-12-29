#pragma once

#include "assistant_connection.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <functional>
#include <vector>

namespace spark3d::ui::desktop {

/// The tool that tells assistants what the person has selected, so that "this face" means something to them.
[[nodiscard]] services::mcp::ExtraTool SelectionTool(std::function<std::vector<viewport::SelectionInfo>()> selected, AssistantConnection::Runner run);

} // namespace spark3d::ui::desktop
