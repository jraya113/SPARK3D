#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <map>
#include <string>
#include <vector>

namespace spark3d::viewport {

/// Where the bodies of an assembly are drawn so that all of them can be seen apart, for
/// ModelScene::SetExplodedView. `spacing` is in percent of the usual gap, and `moved` is added by hand, for
/// each body. Welds keep their place, and are hidden as soon as a part is away from its own. Empty when
/// there are no two parts.
[[nodiscard]] std::vector<BodyShift> ExplodedShifts(const document::ICommandSession& session, double spacing,
                                                    const std::map<std::string, kernel::Vec3>& moved = {});
/// Whether there are two bodies that can be drawn apart. Welds do not count.
[[nodiscard]] bool HasPartsToExplode(const document::ICommandSession& session);

} // namespace spark3d::viewport
