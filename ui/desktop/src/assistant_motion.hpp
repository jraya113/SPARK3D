#pragma once

#include "assistant_connection.hpp"
#include "spark3d/motion/study_scene.hpp"

#include <vector>

namespace spark3d::ui::desktop {

/// The tools with which assistants set up motion studies and work them out.
[[nodiscard]] std::vector<services::mcp::ExtraTool> MotionTools(document::ICommandSession& session, motion::DensityOf densityOf,
                                                                const AssistantConnection::Host& host);

} // namespace spark3d::ui::desktop
