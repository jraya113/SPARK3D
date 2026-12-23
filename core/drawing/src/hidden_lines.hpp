#pragma once

#include "spark3d/drawing/view_geometry.hpp"

#include <TopoDS_Shape.hxx>

#include <vector>

namespace spark3d::drawing::detail {

/// Whether the exact search for hidden lines could take minutes for this shape, or never end. That
/// is so for coils, threads, gear teeth and other free-form faces.
[[nodiscard]] bool NeedsMesh(const TopoDS_Shape& shape);

struct MeshLines {
    std::vector<DrawnCurve> curves;
    double slack = 0.0; // How far a line can be from the edge that it stands for
};

/// The lines of a view, with a mesh to find out what hides what. Straight edges, and round ones that
/// are seen from the front, are still exact. Writes a mesh to the shape.
[[nodiscard]] MeshLines LinesFromMesh(const TopoDS_Shape& shape, const Frame& frame);

} // namespace spark3d::drawing::detail
