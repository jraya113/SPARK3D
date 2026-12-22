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
#include <gp_Vec.hxx>

#include <optional>
#include <string>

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
