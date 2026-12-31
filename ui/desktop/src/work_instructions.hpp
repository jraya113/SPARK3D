#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/presentation/presentation_types.hpp"

#include <string>

namespace spark3d::ui::desktop {

/// One build step per body, and a parts list that states `material`.
[[nodiscard]] presentation::PresentationDocument WorkInstructions(
    const document::ICommandSession& session, const std::string& title, const std::string& material);

} // namespace spark3d::ui::desktop
