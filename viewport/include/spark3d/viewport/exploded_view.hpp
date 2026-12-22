#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <vector>

namespace spark3d::viewport {

/// Where the bodies of an assembly are drawn so that all of them can be seen apart, for
/// ModelScene::SetExplodedView. `spacing` is in percent of the usual gap. Empty with fewer than two bodies.
[[nodiscard]] std::vector<BodyShift> ExplodedShifts(const document::ICommandSession& session, double spacing);

} // namespace spark3d::viewport
