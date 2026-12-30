#pragma once

#include "spark3d/viewport/viewport_types.hpp"

#include <QJsonArray>

#include <vector>

namespace spark3d::ui::desktop {

/// Selected bodies, faces, edges, corners and sketches with their IDs, for AI programs and add-ons.
[[nodiscard]] QJsonArray DescribeSelection(const std::vector<viewport::SelectionInfo>& selected);

} // namespace spark3d::ui::desktop
