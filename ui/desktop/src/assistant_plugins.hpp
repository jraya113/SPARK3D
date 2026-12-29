#pragma once

#include "assistant_connection.hpp"

#include <vector>

namespace spark3d::ui::desktop {

class PluginController;

/// The tools with which assistants use the plugins that the person has switched on. They cannot add one or switch one on.
[[nodiscard]] std::vector<services::mcp::ExtraTool> PluginTools(PluginController& plugins, const AssistantConnection::Host& host);

} // namespace spark3d::ui::desktop
