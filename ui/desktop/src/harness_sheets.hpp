#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"

#include <vector>

namespace spark3d::ui::desktop {

/// Every cable harness of the model, the way drawings show it.
[[nodiscard]] std::vector<drawing::HarnessSheet> HarnessSheetsOf(const document::ICommandSession& session);

} // namespace spark3d::ui::desktop
