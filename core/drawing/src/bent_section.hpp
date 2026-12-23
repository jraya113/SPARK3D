#pragma once

#include "spark3d/drawing/view_geometry.hpp"

#include <TopoDS_Shape.hxx>

#include <vector>

namespace spark3d::drawing::detail {

/// A cutting line with bends. What lies between it and the viewer is taken away.
struct BentCut {
    Frame parent{};           // Of the view that the line is drawn in
    std::vector<Vec2> line{}; // In the coordinates of that view
    Vec2 viewer{};            // Unit vector in it, from the line to the viewer of the section
};

/// Whether the cut takes this point of the model away. A point on the line itself stays.
[[nodiscard]] bool IsTaken(const BentCut& cut, const Vec3& point);

struct BentResult {
    TopoDS_Shape shape;                                // Null when nothing is left
    std::vector<std::vector<TopoDS_Shape>> faces; // The cut faces, by the stretch of the line
};
/// Throws Standard_Failure when that is not possible.
[[nodiscard]] BentResult CutAlong(const TopoDS_Shape& shape, const BentCut& cut);

/// The outlines of the cut faces of all bodies, by the stretch of the line, in the coordinates of the section.
using StretchOutlines = std::vector<std::vector<std::pair<Vec2, Vec2>>>;

/// A section does not show where its line bends: takes the edges there away. In the middle of a half section
/// a center line takes their place.
void HideBends(const BentCut& cut, const Frame& section, const StretchOutlines& outlines, double slack, ViewGeometry& out);

} // namespace spark3d::drawing::detail
