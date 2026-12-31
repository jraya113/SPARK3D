#pragma once

#include "assistant_connection.hpp"

#include <vector>

namespace spark3d::ui::desktop {

class Simulation;

/// The tools with which assistants set up studies of stress, heat and the like, solve them, and find lighter shapes.
[[nodiscard]] std::vector<services::mcp::ExtraTool> StudyTools(Simulation& simulation, document::ICommandSession& session, const AssistantConnection::Host& host);

} // namespace spark3d::ui::desktop
