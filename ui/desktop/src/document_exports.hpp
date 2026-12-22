#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/io/io_types.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/presentation/presentation_types.hpp"

#include <string>

namespace spark3d::ui::desktop {

/// Every body of the document as one shape, each at its own place.
[[nodiscard]] kernel::Result<kernel::Shape> AllBodies(const document::ICommandSession& session);

/// Every body of the document as its own part.
[[nodiscard]] io::AssemblyDocument AssemblyOf(
    const document::ICommandSession& session, const std::string& name);

/// One build step per body, and a parts list that states `material`.
[[nodiscard]] presentation::PresentationDocument WorkInstructions(
    const document::ICommandSession& session, const std::string& title, const std::string& material);

} // namespace spark3d::ui::desktop
