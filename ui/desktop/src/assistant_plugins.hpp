#pragma once

#include "assistant_connection.hpp"

#include <vector>

namespace spark3d::ui::desktop {

class PluginController;

/// The tools with which assistants use the add-ons that the person has switched on, except those with a program. They cannot add one or switch one on.
[[nodiscard]] std::vector<services::mcp::ExtraTool> PluginTools(PluginController& plugins, const document::ICommandSession& session, const AssistantConnection::Host& host);

} // namespace spark3d::ui::desktop
