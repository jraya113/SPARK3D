#pragma once

#include "spark3d/drawing/view_geometry.hpp"

namespace spark3d::drawing::detail {

/// The lines that the user drew in this draft view, as edges that dimensions can hold on to.
[[nodiscard]] ViewGeometry DraftGeometry(const Sheet& sheet, const View& view);

} // namespace spark3d::drawing::detail
