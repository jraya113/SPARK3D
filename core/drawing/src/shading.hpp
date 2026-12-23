#pragma once

#include "spark3d/drawing/view_geometry.hpp"

#include <TopoDS_Shape.hxx>

#include <array>
#include <vector>

namespace spark3d::drawing {

struct ShadedShape {
    TopoDS_Shape shape;
    std::array<double, 3> color;
};

/// A picture of the faces, lit from the upper left. It covers what `geometry` shows, at the scale and with the
/// breaks of the view. Around the part it is clear.
[[nodiscard]] Raster Shade(const std::vector<ShadedShape>& shapes, const View& view, const ViewGeometry& geometry);

} // namespace spark3d::drawing
