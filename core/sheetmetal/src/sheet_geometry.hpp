#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <NCollection_IndexedMap.hxx>
#include <Standard_Failure.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Solid.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <optional>
#include <string>
#include <vector>

/// Private to core/sheetmetal.
namespace spark3d::sheetmetal {

using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

constexpr double kLengthTolerance = 1.0e-3; // Points closer than this are the same, in mm
constexpr double kAngleTolerance = 5.0e-3;  // Radians; imported parts are not exact

[[nodiscard]] ShapeMap SubShapes(const TopoDS_Shape& shape, TopAbs_ShapeEnum type);

/// The only solid of a body. Null when it has none or several.
[[nodiscard]] TopoDS_Solid OnlySolid(const TopoDS_Shape& shape);

struct SurfacePoint {
    gp_Pnt point;
    gp_Dir normal; // Out of the material
};

/// A point inside the face, away from its holes.
[[nodiscard]] std::optional<SurfacePoint> PointInside(const TopoDS_Face& face);

/// The outward normal of a face at a point on one of its edges.
[[nodiscard]] std::optional<gp_Dir> NormalAt(const TopoDS_Face& face, const gp_Pnt& point);

/// How far the material goes on from `point` on the surface along `direction`. 0 when it does not.
[[nodiscard]] double MaterialDepth(const TopoDS_Shape& solid, const gp_Pnt& point, const gp_Dir& direction);

/// The history of a shape whose parts were moved. Every face and edge of `after` is looked for in
/// `before`, where each of `moves` could have taken it.
[[nodiscard]] kernel::TopologyHistory TraceMoved(
    const TopoDS_Shape& before, const TopoDS_Shape& after, const std::vector<gp_Trsf>& moves);

/// Where the inside of a face went that changed its form, such as a bend that was unfolded.
struct FaceTrace {
    int before = -1;
    SurfacePoint after;
};
void AddTraces(kernel::TopologyHistory& history, const TopoDS_Shape& after, const std::vector<FaceTrace>& traces);

/// Joins shapes that touch. Null when that fails.
[[nodiscard]] TopoDS_Shape JoinAll(const std::vector<TopoDS_Shape>& shapes);
[[nodiscard]] TopoDS_Shape CutAway(const TopoDS_Shape& shape, const TopoDS_Shape& tool);
[[nodiscard]] TopoDS_Shape Overlap(const TopoDS_Shape& a, const TopoDS_Shape& b);

/// Everything on the side of the plane where its normal points, up to `size` mm away.
[[nodiscard]] TopoDS_Shape HalfSpace(const gp_Pnt& point, const gp_Dir& normal, double size);

/// A length that is larger than the shape.
[[nodiscard]] double ReachOf(const TopoDS_Shape& shape);

[[nodiscard]] double AreaOf(const TopoDS_Shape& shape);
[[nodiscard]] double VolumeOf(const TopoDS_Shape& shape);

/// Runs `action` and turns an exception of Open CASCADE into a failure.
template <typename Action>
auto Guarded(const char* failure, const Action& action) -> decltype(action()) {
    try {
        return action();
    } catch (const Standard_Failure& ex) {
        const std::string reason = ex.what() ? ex.what() : "";
        return decltype(action())::Failure(std::string(failure) + (reason.empty() ? "" : ": " + reason));
    }
}

} // namespace spark3d::sheetmetal
