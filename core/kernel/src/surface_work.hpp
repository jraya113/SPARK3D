#pragma once

#include "spark3d/kernel/surface_features.hpp"

#include <BRepBuilderAPI_Copy.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>

#include <functional>
#include <numbers>
#include <optional>
#include <vector>

// Private to core/kernel: what the commands for surfaces share.
namespace spark3d::kernel::surface_work {

using Out = Result<Shape>;
using Faces = NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher>;

inline constexpr double kSewing = 1.0e-4;
inline constexpr double kDegree = std::numbers::pi / 180.0;

inline TopoDS_Shape CopyOf(const TopoDS_Shape& shape) {
    return BRepBuilderAPI_Copy(shape, false).Shape();
}

double AreaOf(const TopoDS_Shape& shape);

/// The faces of `parts`, joined where they meet. One shell or face when they all hang together.
TopoDS_Shape Sewn(const std::vector<TopoDS_Shape>& parts);

Out CheckedSurface(const TopoDS_Shape& shape, const char* failure);

/// An edge with the side of a face that it bounds.
struct Side {
    TopoDS_Edge edge; // Runs as it does in the face, whose material lies to its left
    TopoDS_Face face;
};

struct Frame {
    gp_Pnt at;
    gp_Dir normal;
    gp_Dir ahead; // Away from the face, at a right angle to the edge
};

std::optional<Frame> FrameAt(const Side& side, double parameter);

using Direction = std::function<std::optional<gp_Dir>(double parameter)>;

/// The face that straight lines of this length sweep out along an edge.
TopoDS_Shape Strip(const TopoDS_Edge& edge, const Direction& direction, double length);

/// The chosen edges of a body, each with its faces. Edges that only close a round face are left out.
Result<std::vector<std::vector<Side>>> SidesOf(const TopoDS_Shape& body, const std::vector<int>& indices);

} // namespace spark3d::kernel::surface_work
