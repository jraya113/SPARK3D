#pragma once

#include "spark3d/drawing/view_geometry.hpp"

#include <TopoDS_Shape.hxx>

#include <optional>
#include <string>
#include <vector>

namespace spark3d::drawing::detail {

/// What a break-out does to the bodies of a view.
struct Opened {
    std::vector<TopoDS_Shape> shapes;          // Null where nothing is left
    std::vector<std::vector<TopoDS_Shape>> cuts; // The cut faces of each shape
    std::vector<double> depths;                // Of each break-out, from the front of the bodies
    std::vector<std::optional<double>> levels; // The same, along the direction to the viewer. Nothing when it opens nothing
};

/// Takes away what lies in front of the depth of each break-out. `shapes` may hold null shapes.
/// Throws Standard_Failure when that is not possible.
[[nodiscard]] Opened BrokenOut(std::vector<TopoDS_Shape> shapes, const std::vector<BreakOut>& breakOuts, const Frame& frame);

/// A plane in the model that a slice shows.
struct SlicePlane {
    Vec3 at{};
    Vec3 normal{};
};

/// The faces where the plane goes through the shape. Empty when it misses the shape.
[[nodiscard]] std::vector<TopoDS_Shape> Sliced(const TopoDS_Shape& shape, const SlicePlane& plane);

/// Turns the lines around break-outs into thin ones.
void MarkOutlines(std::vector<DrawnCurve>& curves, const std::vector<BreakOut>& breakOuts, double slack);

} // namespace spark3d::drawing::detail
