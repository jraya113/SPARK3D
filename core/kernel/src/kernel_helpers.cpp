#include "kernel_helpers.hpp"

#include "spark3d/kernel/mesh_shape.hpp"

#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>

#include <cmath>
#include <sstream>
#include <string>

namespace spark3d::kernel::detail {

bool NormalizeVec(const Vec3& v, Vec3& out) {
    const double len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len <= kEps) {
        return false;
    }
    out = Vec3{v.x / len, v.y / len, v.z / len};
    return true;
}

bool MakeAx2(const Plane3& plane, gp_Ax2& out) {
    Vec3 n{};
    Vec3 x{};
    if (!NormalizeVec(plane.normal, n) || !NormalizeVec(plane.xDir, x)) {
        return false;
    }
    try {
        out = gp_Ax2(ToPoint(plane.origin), gp_Dir(n.x, n.y, n.z), gp_Dir(x.x, x.y, x.z));
        return true;
    } catch (const Standard_Failure&) {
        return false;
    }
}

bool MakeAx2FromAxis(const Axis3& axis, gp_Ax2& out) {
    Vec3 d{};
    if (!NormalizeVec(axis.direction, d)) {
        return false;
    }
    try {
        out = gp_Ax2(ToPoint(axis.origin), gp_Dir(d.x, d.y, d.z));
        return true;
    } catch (const Standard_Failure&) {
        return false;
    }
}

bool MakeAx1(const Axis3& axis, gp_Ax1& out) {
    Vec3 d{};
    if (!NormalizeVec(axis.direction, d)) {
        return false;
    }
    out = gp_Ax1(ToPoint(axis.origin), gp_Dir(d.x, d.y, d.z));
    return true;
}

std::string FormatFailure(const char* op, const Standard_Failure& ex) {
    std::ostringstream oss;
    oss << op << " failed";
    if (ex.what() != nullptr && ex.what()[0] != '\0') {
        oss << ": " << ex.what();
    }
    return oss.str();
}

bool HasFaces(const TopoDS_Shape& shape, int least) {
    for (TopExp_Explorer face(shape, TopAbs_FACE); face.More(); face.Next()) {
        if (--least <= 0) {
            return true;
        }
    }
    return false;
}

bool IsValidTopology(const TopoDS_Shape& shape, bool parallel) {
    if (!IsMesh(WrapShape(shape))) {
        return BRepCheck_Analyzer(shape, true, parallel && HasFaces(shape, 30)).IsValid();
    }
    if (shape.ShapeType() == TopAbs_FACE) {
        TopLoc_Location place;
        const auto triangles = BRep_Tool::Triangulation(TopoDS::Face(shape), place);
        return !triangles.IsNull() && triangles->NbTriangles() > 0;
    }
    for (TopoDS_Iterator part(shape); part.More(); part.Next()) {
        if (!IsValidTopology(part.Value(), parallel)) {
            return false;
        }
    }
    return true;
}

Result<Shape> CheckResult(const char* op, const TopoDS_Shape& shape, bool parallel) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure(std::string(op) + " produced a null shape");
    }
    if (!IsValidTopology(shape, parallel)) {
        return Result<Shape>::Failure(std::string(op) + " produced an invalid B-Rep shape");
    }
    return Result<Shape>::Success(WrapShape(shape));
}

int SubShapeCount(const TopoDS_Shape& shape, TopAbs_ShapeEnum type) {
    ShapeMap found;
    TopExp::MapShapes(shape, type, found);
    return found.Extent();
}

int CountSolids(const TopoDS_Shape& shape) {
    return SubShapeCount(shape, TopAbs_SOLID);
}

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props);
    return props.Mass();
}

} // namespace spark3d::kernel::detail
