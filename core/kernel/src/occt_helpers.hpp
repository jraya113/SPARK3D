#pragma once

#include "shape_impl.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <NCollection_IndexedMap.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <string>

namespace spark3d::kernel {

/// Private to core/kernel.
using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

inline ShapeMap SubShapes(const TopoDS_Shape& shape, TopAbs_ShapeEnum type) {
    ShapeMap map;
    if (!shape.IsNull()) {
        TopExp::MapShapes(shape, type, map);
    }
    return map;
}

inline gp_Pnt ToPoint(const Vec3& p) {
    return {p.x, p.y, p.z};
}
inline gp_Vec ToVector(const Vec3& v) {
    return {v.x, v.y, v.z};
}
/// Throws Standard_Failure for a zero vector.
inline gp_Dir ToDirection(const Vec3& v) {
    return {v.x, v.y, v.z};
}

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

/// The curve in space. Null when it has no length.
TopoDS_Edge MakeCurveEdge(const ProfileCurve& curve, const Plane3& plane);

} // namespace spark3d::kernel
