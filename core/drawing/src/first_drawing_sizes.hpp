#pragma once

#include "spark3d/drawing/arrange.hpp"

#include <vector>

namespace spark3d::drawing {

/// Whether the outline is one circle, so that the part was probably turned.
[[nodiscard]] bool IsRoundOutline(const ViewGeometry& geometry);

/// The sizes of a first drawing: places, diameters, radii, bolt circles, angles and what lies inside. `views` are
/// the straight views, the front first, and their hole notes are on the sheet already.
void AddFirstSizes(Drawing& drawing, Sheet& sheet, const std::vector<int>& views, const Model& model, const AutoOptions& options);

} // namespace spark3d::drawing
