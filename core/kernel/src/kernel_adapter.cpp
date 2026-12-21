#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <BRepTools.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GProp_GProps.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Message_PrinterOStream.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <cmath>
#include <limits>
#include <sstream>

namespace spark3d::kernel {

using ShapeIndexedMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
using ShapeList = NCollection_List<TopoDS_Shape>;

struct ShapeImpl {
    TopoDS_Shape shape;
};

namespace {

constexpr double kEps = 1.0e-9;

Shape WrapShape(const TopoDS_Shape& shape) {
    auto impl = std::make_shared<ShapeImpl>();
    impl->shape = shape;
    return Shape(std::move(impl));
}

const TopoDS_Shape& UnwrapShape(const Shape& shape) {
    static const TopoDS_Shape kNullShape;
    if (!shape.Impl()) {
        return kNullShape;
    }
    return shape.Impl()->shape;
}

gp_Pnt ToPnt(const Vec3& v) {
    return gp_Pnt(v.x, v.y, v.z);
}

Vec3 FromPnt(const gp_Pnt& p) {
    return Vec3{p.X(), p.Y(), p.Z()};
}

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
        out = gp_Ax2(ToPnt(plane.origin), gp_Dir(n.x, n.y, n.z), gp_Dir(x.x, x.y, x.z));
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
        out = gp_Ax2(ToPnt(axis.origin), gp_Dir(d.x, d.y, d.z));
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
    out = gp_Ax1(ToPnt(axis.origin), gp_Dir(d.x, d.y, d.z));
    return true;
}

FaceSurfaceType ToSurfaceType(GeomAbs_SurfaceType type) {
    switch (type) {
    case GeomAbs_Plane:
        return FaceSurfaceType::Plane;
    case GeomAbs_Cylinder:
        return FaceSurfaceType::Cylinder;
    case GeomAbs_Cone:
        return FaceSurfaceType::Cone;
    case GeomAbs_Sphere:
        return FaceSurfaceType::Sphere;
    case GeomAbs_Torus:
        return FaceSurfaceType::Torus;
    case GeomAbs_BSplineSurface:
        return FaceSurfaceType::BSpline;
    case GeomAbs_BezierSurface:
        return FaceSurfaceType::Bezier;
    default:
        return FaceSurfaceType::Other;
    }
}

BoundingBox ComputeBoundsForShape(const TopoDS_Shape& shape) {
    BoundingBox bb{};
    Bnd_Box box;
    BRepBndLib::AddOptimal(shape, box, false, false);
    if (box.IsVoid()) {
        return bb;
    }
    double xmin = 0.0;
    double ymin = 0.0;
    double zmin = 0.0;
    double xmax = 0.0;
    double ymax = 0.0;
    double zmax = 0.0;
    box.Get(xmin, ymin, zmin, xmax, ymax, zmax);
    bb.min = {xmin, ymin, zmin};
    bb.max = {xmax, ymax, zmax};
    return bb;
}

std::string FormatFailure(const char* op, const Standard_Failure& ex) {
    std::ostringstream oss;
    oss << op << " failed";
    if (ex.what() != nullptr && ex.what()[0] != '\0') {
        oss << ": " << ex.what();
    }
    return oss.str();
}

Result<Shape> CheckResult(const char* op, const TopoDS_Shape& shape) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure(std::string(op) + " produced a null shape");
    }
    BRepCheck_Analyzer analyzer(shape, true);
    if (!analyzer.IsValid()) {
        return Result<Shape>::Failure(std::string(op) + " produced an invalid B-Rep shape");
    }
    return Result<Shape>::Success(WrapShape(shape));
}

} // namespace

Shape::Shape(std::shared_ptr<const ShapeImpl> impl) noexcept
    : impl_(std::move(impl)) {}

bool Shape::IsNull() const noexcept {
    return !impl_ || impl_->shape.IsNull();
}

Result<Shape> KernelAdapter::MakeRectangleFace(double width, double height, const Plane3& plane) {
    if (width <= kEps || height <= kEps) {
        return Result<Shape>::Failure("MakeRectangleFace: width and height must be positive");
    }
    gp_Ax2 ax2;
    if (!MakeAx2(plane, ax2)) {
        return Result<Shape>::Failure("MakeRectangleFace: invalid plane definition");
    }
    try {
        const gp_Pnt origin = ax2.Location();
        const gp_Vec vx(ax2.XDirection());
        const gp_Vec vy(ax2.YDirection());

        const gp_Pnt p0 = origin;
        const gp_Pnt p1 = origin.Translated(vx * width);
        const gp_Pnt p2 = p1.Translated(vy * height);
        const gp_Pnt p3 = origin.Translated(vy * height);

        BRepBuilderAPI_MakeWire wireBuilder;
        wireBuilder.Add(BRepBuilderAPI_MakeEdge(p0, p1).Edge());
        wireBuilder.Add(BRepBuilderAPI_MakeEdge(p1, p2).Edge());
        wireBuilder.Add(BRepBuilderAPI_MakeEdge(p2, p3).Edge());
        wireBuilder.Add(BRepBuilderAPI_MakeEdge(p3, p0).Edge());
        if (!wireBuilder.IsDone()) {
            return Result<Shape>::Failure("MakeRectangleFace: failed to construct closed wire");
        }
        BRepBuilderAPI_MakeFace faceBuilder(gp_Pln(ax2), wireBuilder.Wire(), true);
        if (!faceBuilder.IsDone()) {
            return Result<Shape>::Failure("MakeRectangleFace: failed to construct planar face");
        }
        return CheckResult("MakeRectangleFace", faceBuilder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeRectangleFace", ex));
    }
}

Result<Shape> KernelAdapter::MakeCircleFace(double radius, const Plane3& plane) {
    if (radius <= kEps) {
        return Result<Shape>::Failure("MakeCircleFace: radius must be positive");
    }
    gp_Ax2 ax2;
    if (!MakeAx2(plane, ax2)) {
        return Result<Shape>::Failure("MakeCircleFace: invalid plane definition");
    }
    try {
        const gp_Circ circ(ax2, radius);
        const TopoDS_Edge edge = BRepBuilderAPI_MakeEdge(circ).Edge();
        const TopoDS_Wire wire = BRepBuilderAPI_MakeWire(edge).Wire();
        BRepBuilderAPI_MakeFace faceBuilder(gp_Pln(ax2), wire, true);
        if (!faceBuilder.IsDone()) {
            return Result<Shape>::Failure("MakeCircleFace: failed to construct face");
        }
        return CheckResult("MakeCircleFace", faceBuilder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeCircleFace", ex));
    }
}

Result<Shape> KernelAdapter::MakePolygonFace(const std::vector<Vec2>& points, const Plane3& plane) {
    if (points.size() < 3) {
        return Result<Shape>::Failure("MakePolygonFace: at least 3 points are required");
    }
    gp_Ax2 ax2;
    if (!MakeAx2(plane, ax2)) {
        return Result<Shape>::Failure("MakePolygonFace: invalid plane definition");
    }
    try {
        const gp_Pnt origin = ax2.Location();
        const gp_Vec vx(ax2.XDirection());
        const gp_Vec vy(ax2.YDirection());

        BRepBuilderAPI_MakeWire wireBuilder;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const Vec2& a = points[i];
            const Vec2& b = points[(i + 1) % points.size()];
            const gp_Pnt pa = origin.Translated(vx * a.u + vy * a.v);
            const gp_Pnt pb = origin.Translated(vx * b.u + vy * b.v);
            if (pa.Distance(pb) <= kEps) {
                return Result<Shape>::Failure("MakePolygonFace: duplicate consecutive vertices");
            }
            wireBuilder.Add(BRepBuilderAPI_MakeEdge(pa, pb).Edge());
        }
        if (!wireBuilder.IsDone()) {
            return Result<Shape>::Failure("MakePolygonFace: failed to construct closed wire");
        }
        BRepBuilderAPI_MakeFace faceBuilder(gp_Pln(ax2), wireBuilder.Wire(), true);
        if (!faceBuilder.IsDone()) {
            return Result<Shape>::Failure("MakePolygonFace: failed to construct planar face");
        }
        return CheckResult("MakePolygonFace", faceBuilder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakePolygonFace", ex));
    }
}

Result<Shape> KernelAdapter::MakeWireFromPoints(const std::vector<Vec3>& points, bool closed) {
    if (points.size() < 2) {
        return Result<Shape>::Failure("MakeWireFromPoints: at least 2 points are required");
    }
    try {
        BRepBuilderAPI_MakeWire wireBuilder;
        const std::size_t segCount = closed ? points.size() : (points.size() - 1);
        for (std::size_t i = 0; i < segCount; ++i) {
            const gp_Pnt pa = ToPnt(points[i]);
            const gp_Pnt pb = ToPnt(points[(i + 1) % points.size()]);
            if (pa.Distance(pb) <= kEps) {
                return Result<Shape>::Failure("MakeWireFromPoints: degenerate segment length");
            }
            wireBuilder.Add(BRepBuilderAPI_MakeEdge(pa, pb).Edge());
        }
        if (!wireBuilder.IsDone()) {
            return Result<Shape>::Failure("MakeWireFromPoints: failed to build wire");
        }
        return CheckResult("MakeWireFromPoints", wireBuilder.Wire());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeWireFromPoints", ex));
    }
}

Result<Shape> KernelAdapter::MakeBox(double dx, double dy, double dz, const Vec3& origin) {
    if (dx <= kEps || dy <= kEps || dz <= kEps) {
        return Result<Shape>::Failure("MakeBox: dimensions (dx, dy, dz) must be positive");
    }
    try {
        BRepPrimAPI_MakeBox builder(ToPnt(origin), dx, dy, dz);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("MakeBox: OCCT builder failed");
        }
        return CheckResult("MakeBox", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeBox", ex));
    }
}

Result<Shape> KernelAdapter::MakeCylinder(double radius, double height, const Axis3& axis) {
    if (radius <= kEps || height <= kEps) {
        return Result<Shape>::Failure("MakeCylinder: radius and height must be positive");
    }
    gp_Ax2 ax2;
    if (!MakeAx2FromAxis(axis, ax2)) {
        return Result<Shape>::Failure("MakeCylinder: invalid axis definition");
    }
    try {
        BRepPrimAPI_MakeCylinder builder(ax2, radius, height);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("MakeCylinder: OCCT builder failed");
        }
        return CheckResult("MakeCylinder", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeCylinder", ex));
    }
}

Result<Shape> KernelAdapter::MakeSphere(double radius, const Vec3& center) {
    if (radius <= kEps) {
        return Result<Shape>::Failure("MakeSphere: radius must be positive");
    }
    try {
        BRepPrimAPI_MakeSphere builder(ToPnt(center), radius);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("MakeSphere: OCCT builder failed");
        }
        return CheckResult("MakeSphere", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeSphere", ex));
    }
}

Result<Shape> KernelAdapter::MakeCone(
    double radiusBottom,
    double radiusTop,
    double height,
    const Axis3& axis) {
    if (radiusBottom < 0.0 || radiusTop < 0.0 || (radiusBottom <= kEps && radiusTop <= kEps) ||
        height <= kEps) {
        return Result<Shape>::Failure("MakeCone: invalid radii or height");
    }
    gp_Ax2 ax2;
    if (!MakeAx2FromAxis(axis, ax2)) {
        return Result<Shape>::Failure("MakeCone: invalid axis definition");
    }
    try {
        BRepPrimAPI_MakeCone builder(ax2, radiusBottom, radiusTop, height);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("MakeCone: OCCT builder failed");
        }
        return CheckResult("MakeCone", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeCone", ex));
    }
}

Result<Shape> KernelAdapter::MakeTorus(double majorRadius, double minorRadius, const Axis3& axis) {
    if (majorRadius <= kEps || minorRadius <= kEps || minorRadius >= majorRadius) {
        return Result<Shape>::Failure(
            "MakeTorus: require majorRadius > minorRadius > 0");
    }
    gp_Ax2 ax2;
    if (!MakeAx2FromAxis(axis, ax2)) {
        return Result<Shape>::Failure("MakeTorus: invalid axis definition");
    }
    try {
        BRepPrimAPI_MakeTorus builder(ax2, majorRadius, minorRadius);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("MakeTorus: OCCT builder failed");
        }
        return CheckResult("MakeTorus", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeTorus", ex));
    }
}

Result<Shape> KernelAdapter::Extrude(const Shape& profileFace, const Vec3& direction, double distance) {
    if (profileFace.IsNull()) {
        return Result<Shape>::Failure("Extrude: profile shape is null");
    }
    if (std::abs(distance) <= kEps) {
        return Result<Shape>::Failure("Extrude: distance must be non-zero");
    }
    Vec3 dir{};
    if (!NormalizeVec(direction, dir)) {
        return Result<Shape>::Failure("Extrude: direction vector must be non-zero");
    }
    try {
        const gp_Vec vec(dir.x * distance, dir.y * distance, dir.z * distance);
        BRepPrimAPI_MakePrism builder(UnwrapShape(profileFace), vec, true);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Extrude: BRepPrimAPI_MakePrism failed");
        }
        return CheckResult("Extrude", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Extrude", ex));
    }
}

Result<Shape> KernelAdapter::Revolve(const Shape& profileFace, const Axis3& axis, double angleRadians) {
    if (profileFace.IsNull()) {
        return Result<Shape>::Failure("Revolve: profile shape is null");
    }
    if (std::abs(angleRadians) <= kEps) {
        return Result<Shape>::Failure("Revolve: angle must be non-zero");
    }
    gp_Ax1 ax1;
    if (!MakeAx1(axis, ax1)) {
        return Result<Shape>::Failure("Revolve: invalid axis definition");
    }
    try {
        BRepPrimAPI_MakeRevol builder(UnwrapShape(profileFace), ax1, angleRadians, true);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Revolve: BRepPrimAPI_MakeRevol failed");
        }
        return CheckResult("Revolve", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Revolve", ex));
    }
}

Result<Shape> KernelAdapter::Loft(const std::vector<Shape>& sections, bool solid, bool ruled) {
    if (sections.size() < 2) {
        return Result<Shape>::Failure("Loft: at least 2 cross-sections are required");
    }
    try {
        BRepOffsetAPI_ThruSections builder(solid, ruled);
        for (const Shape& sec : sections) {
            const TopoDS_Shape& s = UnwrapShape(sec);
            if (s.IsNull()) {
                return Result<Shape>::Failure("Loft: section shape is null");
            }
            if (s.ShapeType() == TopAbs_WIRE) {
                builder.AddWire(TopoDS::Wire(s));
            } else if (s.ShapeType() == TopAbs_FACE) {
                const TopoDS_Wire outerWire = BRepTools::OuterWire(TopoDS::Face(s));
                builder.AddWire(outerWire);
            } else {
                TopExp_Explorer exp(s, TopAbs_WIRE);
                if (!exp.More()) {
                    return Result<Shape>::Failure("Loft: section must be a wire or face");
                }
                builder.AddWire(TopoDS::Wire(exp.Current()));
            }
        }
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Loft: BRepOffsetAPI_ThruSections failed");
        }
        return CheckResult("Loft", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Loft", ex));
    }
}

Result<Shape> KernelAdapter::Sweep(const Shape& profileFace, const Shape& spineWire) {
    if (profileFace.IsNull() || spineWire.IsNull()) {
        return Result<Shape>::Failure("Sweep: profile and spine must not be null");
    }
    try {
        const TopoDS_Shape& spineShape = UnwrapShape(spineWire);
        TopoDS_Wire wire;
        if (spineShape.ShapeType() == TopAbs_WIRE) {
            wire = TopoDS::Wire(spineShape);
        } else {
            TopExp_Explorer exp(spineShape, TopAbs_WIRE);
            if (!exp.More()) {
                return Result<Shape>::Failure("Sweep: spine must be a wire");
            }
            wire = TopoDS::Wire(exp.Current());
        }
        BRepOffsetAPI_MakePipe builder(wire, UnwrapShape(profileFace));
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Sweep: BRepOffsetAPI_MakePipe failed");
        }
        return CheckResult("Sweep", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Sweep", ex));
    }
}

Result<Shape> KernelAdapter::Boolean(const Shape& lhs, const Shape& rhs, BooleanOp op) {
    if (lhs.IsNull() || rhs.IsNull()) {
        return Result<Shape>::Failure("Boolean: operands must not be null");
    }
    try {
        TopoDS_Shape result;
        const char* opName = "Boolean";
        switch (op) {
        case BooleanOp::Fuse: {
            opName = "Boolean(Fuse)";
            BRepAlgoAPI_Fuse algo(UnwrapShape(lhs), UnwrapShape(rhs));
            algo.Build();
            if (!algo.IsDone()) {
                return Result<Shape>::Failure("Boolean(Fuse): OCCT algorithm failed");
            }
            result = algo.Shape();
            break;
        }
        case BooleanOp::Cut: {
            opName = "Boolean(Cut)";
            BRepAlgoAPI_Cut algo(UnwrapShape(lhs), UnwrapShape(rhs));
            algo.Build();
            if (!algo.IsDone()) {
                return Result<Shape>::Failure("Boolean(Cut): OCCT algorithm failed");
            }
            result = algo.Shape();
            break;
        }
        case BooleanOp::Common: {
            opName = "Boolean(Common)";
            BRepAlgoAPI_Common algo(UnwrapShape(lhs), UnwrapShape(rhs));
            algo.Build();
            if (!algo.IsDone()) {
                return Result<Shape>::Failure("Boolean(Common): OCCT algorithm failed");
            }
            result = algo.Shape();
            break;
        }
        }
        return CheckResult(opName, result);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Boolean", ex));
    }
}

Result<Shape> KernelAdapter::FilletEdges(
    const Shape& solid,
    const std::vector<int>& edgeIndices,
    double radius) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("FilletEdges: input solid is null");
    }
    if (radius <= kEps) {
        return Result<Shape>::Failure("FilletEdges: radius must be strictly positive");
    }
    if (edgeIndices.empty()) {
        return Result<Shape>::Failure("FilletEdges: no edges specified");
    }
    try {
        ShapeIndexedMap edgeMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_EDGE, edgeMap);

        BRepFilletAPI_MakeFillet fillet(UnwrapShape(solid));
        for (int idx : edgeIndices) {
            if (idx < 0 || idx >= edgeMap.Extent()) {
                return Result<Shape>::Failure(
                    "FilletEdges: edge index out of range (" + std::to_string(idx) + ")");
            }
            fillet.Add(radius, TopoDS::Edge(edgeMap.FindKey(idx + 1)));
        }
        fillet.Build();
        if (!fillet.IsDone()) {
            return Result<Shape>::Failure(
                "FilletEdges: failed to build fillet with radius " + std::to_string(radius));
        }
        return CheckResult("FilletEdges", fillet.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("FilletEdges", ex));
    }
}

Result<Shape> KernelAdapter::ChamferEdges(
    const Shape& solid,
    const std::vector<int>& edgeIndices,
    double distance) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("ChamferEdges: input solid is null");
    }
    if (distance <= kEps) {
        return Result<Shape>::Failure("ChamferEdges: distance must be strictly positive");
    }
    if (edgeIndices.empty()) {
        return Result<Shape>::Failure("ChamferEdges: no edges specified");
    }
    try {
        ShapeIndexedMap edgeMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_EDGE, edgeMap);

        BRepFilletAPI_MakeChamfer chamfer(UnwrapShape(solid));
        for (int idx : edgeIndices) {
            if (idx < 0 || idx >= edgeMap.Extent()) {
                return Result<Shape>::Failure(
                    "ChamferEdges: edge index out of range (" + std::to_string(idx) + ")");
            }
            chamfer.Add(distance, TopoDS::Edge(edgeMap.FindKey(idx + 1)));
        }
        chamfer.Build();
        if (!chamfer.IsDone()) {
            return Result<Shape>::Failure(
                "ChamferEdges: failed to build chamfer with distance " + std::to_string(distance));
        }
        return CheckResult("ChamferEdges", chamfer.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ChamferEdges", ex));
    }
}

Result<Shape> KernelAdapter::PushPullFace(const Shape& solid, int faceIndex, double offsetDistance) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("PushPullFace: input solid is null");
    }
    if (std::abs(offsetDistance) <= kEps) {
        return DeepCopy(solid);
    }
    try {
        ShapeIndexedMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);
        if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
            return Result<Shape>::Failure(
                "PushPullFace: face index out of range (" + std::to_string(faceIndex) + ")");
        }
        const TopoDS_Face face = TopoDS::Face(faceMap.FindKey(faceIndex + 1));
        BRepAdaptor_Surface surf(face);
        if (surf.GetType() != GeomAbs_Plane) {
            // Non-planar fallback via BRepOffsetAPI_MakeOffsetShape on the face.
            BRepOffsetAPI_MakeOffsetShape offsetBuilder;
            offsetBuilder.PerformByJoin(face, offsetDistance, 1.0e-4);
            if (!offsetBuilder.IsDone()) {
                return Result<Shape>::Failure(
                    "PushPullFace: non-planar offset failed for face index " +
                    std::to_string(faceIndex));
            }
            BRepTools_ReShape reshape;
            reshape.Replace(face, offsetBuilder.Shape());
            return CheckResult("PushPullFace(ReShape)", reshape.Apply(UnwrapShape(solid)));
        }

        // Compute outward unit normal accounting for face orientation.
        gp_Dir nDir = surf.Plane().Axis().Direction();
        if (face.Orientation() == TopAbs_REVERSED) {
            nDir.Reverse();
        }
        const gp_Vec offsetVec(nDir.X() * offsetDistance,
                               nDir.Y() * offsetDistance,
                               nDir.Z() * offsetDistance);

        // Extrude the face along its outward normal (push = fuse, pull = cut).
        BRepPrimAPI_MakePrism prism(face, offsetVec, true);
        prism.Build();
        if (!prism.IsDone()) {
            return Result<Shape>::Failure("PushPullFace: failed to extrude face delta");
        }

        TopoDS_Shape combined;
        if (offsetDistance > 0.0) {
            BRepAlgoAPI_Fuse fuse(UnwrapShape(solid), prism.Shape());
            fuse.Build();
            if (!fuse.IsDone()) {
                return Result<Shape>::Failure("PushPullFace: fuse failed");
            }
            combined = fuse.Shape();
        } else {
            BRepAlgoAPI_Cut cut(UnwrapShape(solid), prism.Shape());
            cut.Build();
            if (!cut.IsDone()) {
                return Result<Shape>::Failure("PushPullFace: cut failed");
            }
            combined = cut.Shape();
        }

        // Unify coplanar adjacent faces created by the prism boolean so topology stays clean.
        try {
            ShapeUpgrade_UnifySameDomain unify(combined, true, true, false);
            unify.Build();
            const TopoDS_Shape unified = unify.Shape();
            if (!unified.IsNull() && BRepCheck_Analyzer(unified, true).IsValid()) {
                combined = unified;
            }
        } catch (const Standard_Failure&) {
            // Keep pre-unify valid boolean result if unification throws.
        }

        return CheckResult("PushPullFace", combined);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("PushPullFace", ex));
    }
}

Result<Shape> KernelAdapter::ReplaceFace(
    const Shape& shape,
    int faceIndex,
    const Shape& replacementFace) {
    if (shape.IsNull() || replacementFace.IsNull()) {
        return Result<Shape>::Failure("ReplaceFace: input shape and replacement must not be null");
    }
    try {
        ShapeIndexedMap faceMap;
        TopExp::MapShapes(UnwrapShape(shape), TopAbs_FACE, faceMap);
        if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
            return Result<Shape>::Failure("ReplaceFace: face index out of range");
        }
        const TopoDS_Shape oldFace = faceMap.FindKey(faceIndex + 1);
        BRepTools_ReShape reshape;
        reshape.Replace(oldFace, UnwrapShape(replacementFace));
        const TopoDS_Shape updated = reshape.Apply(UnwrapShape(shape));
        return CheckResult("ReplaceFace", updated);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ReplaceFace", ex));
    }
}

Result<Shape> KernelAdapter::HollowSolid(
    const Shape& solid,
    const std::vector<int>& openFaceIndices,
    double thickness) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("HollowSolid: input solid is null");
    }
    if (std::abs(thickness) <= kEps) {
        return Result<Shape>::Failure("HollowSolid: thickness must be non-zero");
    }
    try {
        ShapeIndexedMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);

        ShapeList facesToRemove;
        for (int idx : openFaceIndices) {
            if (idx < 0 || idx >= faceMap.Extent()) {
                return Result<Shape>::Failure("HollowSolid: face index out of range");
            }
            facesToRemove.Append(faceMap.FindKey(idx + 1));
        }

        BRepOffsetAPI_MakeThickSolid builder;
        builder.MakeThickSolidByJoin(UnwrapShape(solid), facesToRemove, thickness, 1.0e-4);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("HollowSolid: BRepOffsetAPI_MakeThickSolid failed");
        }
        return CheckResult("HollowSolid", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("HollowSolid", ex));
    }
}

Result<Shape> KernelAdapter::DeepCopy(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("DeepCopy: input shape is null");
    }
    try {
        BRepBuilderAPI_Copy copier(UnwrapShape(shape), true);
        return Result<Shape>::Success(WrapShape(copier.Shape()));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("DeepCopy", ex));
    }
}

Result<std::string> KernelAdapter::SerializeBrep(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<std::string>::Failure("SerializeBrep: input shape is null");
    }
    try {
        std::ostringstream oss;
        BRepTools::Write(UnwrapShape(shape), oss);
        if (!oss) {
            return Result<std::string>::Failure("SerializeBrep: stream write failed");
        }
        return Result<std::string>::Success(oss.str());
    } catch (const Standard_Failure& ex) {
        return Result<std::string>::Failure(FormatFailure("SerializeBrep", ex));
    }
}

Result<Shape> KernelAdapter::DeserializeBrep(std::string_view brepText) {
    if (brepText.empty()) {
        return Result<Shape>::Failure("DeserializeBrep: empty BREP payload");
    }
    try {
        std::istringstream iss{std::string(brepText)};
        TopoDS_Shape shape;
        BRep_Builder builder;
        BRepTools::Read(shape, iss, builder);
        return CheckResult("DeserializeBrep", shape);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("DeserializeBrep", ex));
    }
}

ValidationReport KernelAdapter::Validate(const Shape& shape) {
    ValidationReport report;
    if (shape.IsNull()) {
        report.isNull = true;
        report.isValid = false;
        report.message = "Shape is null";
        return report;
    }

    report.isNull = false;
    const TopoDS_Shape& s = UnwrapShape(shape);

    ShapeIndexedMap solids;
    ShapeIndexedMap faces;
    ShapeIndexedMap edges;
    TopExp::MapShapes(s, TopAbs_SOLID, solids);
    TopExp::MapShapes(s, TopAbs_FACE, faces);
    TopExp::MapShapes(s, TopAbs_EDGE, edges);

    report.solidCount = solids.Extent();
    report.faceCount = faces.Extent();
    report.edgeCount = edges.Extent();

    BRepCheck_Analyzer analyzer(s, true);
    report.isValid = analyzer.IsValid();
    report.message = report.isValid ? "Valid B-Rep topology"
                                    : "BRepCheck_Analyzer reported invalid topology";
    return report;
}

Result<double> KernelAdapter::ComputeVolume(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<double>::Failure("ComputeVolume: shape is null");
    }
    try {
        GProp_GProps props;
        BRepGProp::VolumeProperties(UnwrapShape(shape), props);
        return Result<double>::Success(props.Mass());
    } catch (const Standard_Failure& ex) {
        return Result<double>::Failure(FormatFailure("ComputeVolume", ex));
    }
}

Result<double> KernelAdapter::ComputeSurfaceArea(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<double>::Failure("ComputeSurfaceArea: shape is null");
    }
    try {
        GProp_GProps props;
        BRepGProp::SurfaceProperties(UnwrapShape(shape), props);
        return Result<double>::Success(props.Mass());
    } catch (const Standard_Failure& ex) {
        return Result<double>::Failure(FormatFailure("ComputeSurfaceArea", ex));
    }
}

Result<BoundingBox> KernelAdapter::ComputeBoundingBox(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<BoundingBox>::Failure("ComputeBoundingBox: shape is null");
    }
    try {
        return Result<BoundingBox>::Success(ComputeBoundsForShape(UnwrapShape(shape)));
    } catch (const Standard_Failure& ex) {
        return Result<BoundingBox>::Failure(FormatFailure("ComputeBoundingBox", ex));
    }
}

std::vector<FaceInfo> KernelAdapter::EnumerateFaces(const Shape& shape) {
    std::vector<FaceInfo> result;
    if (shape.IsNull()) {
        return result;
    }
    ShapeIndexedMap faceMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_FACE, faceMap);
    result.reserve(static_cast<std::size_t>(faceMap.Extent()));

    for (int i = 1; i <= faceMap.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faceMap.FindKey(i));
        FaceInfo info;
        info.index = i - 1;

        GProp_GProps props;
        BRepGProp::SurfaceProperties(face, props);
        info.area = props.Mass();
        info.centroid = FromPnt(props.CentreOfMass());
        info.bounds = ComputeBoundsForShape(face);

        BRepAdaptor_Surface surf(face);
        info.surfaceType = ToSurfaceType(surf.GetType());

        const double uMid = 0.5 * (surf.FirstUParameter() + surf.LastUParameter());
        const double vMid = 0.5 * (surf.FirstVParameter() + surf.LastVParameter());
        gp_Pnt p;
        gp_Vec n;
        BRepGProp_Face propFace(face);
        propFace.Normal(uMid, vMid, p, n);
        if (n.Magnitude() > kEps) {
            n.Normalize();
            info.normal = Vec3{n.X(), n.Y(), n.Z()};
        }
        result.push_back(info);
    }
    return result;
}

std::vector<EdgeInfo> KernelAdapter::EnumerateEdges(const Shape& shape) {
    std::vector<EdgeInfo> result;
    if (shape.IsNull()) {
        return result;
    }
    ShapeIndexedMap edgeMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_EDGE, edgeMap);
    result.reserve(static_cast<std::size_t>(edgeMap.Extent()));

    for (int i = 1; i <= edgeMap.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edgeMap.FindKey(i));
        EdgeInfo info;
        info.index = i - 1;

        GProp_GProps props;
        BRepGProp::LinearProperties(edge, props);
        info.length = props.Mass();
        info.midpoint = FromPnt(props.CentreOfMass());
        info.bounds = ComputeBoundsForShape(edge);
        result.push_back(info);
    }
    return result;
}

Result<Shape> KernelAdapter::GetFaceSubShape(const Shape& shape, int faceIndex) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("GetFaceSubShape: shape is null");
    }
    ShapeIndexedMap faceMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_FACE, faceMap);
    if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
        return Result<Shape>::Failure("GetFaceSubShape: face index out of range");
    }
    return Result<Shape>::Success(WrapShape(faceMap.FindKey(faceIndex + 1)));
}

Result<Shape> KernelAdapter::GetEdgeSubShape(const Shape& shape, int edgeIndex) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("GetEdgeSubShape: shape is null");
    }
    ShapeIndexedMap edgeMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_EDGE, edgeMap);
    if (edgeIndex < 0 || edgeIndex >= edgeMap.Extent()) {
        return Result<Shape>::Failure("GetEdgeSubShape: edge index out of range");
    }
    return Result<Shape>::Success(WrapShape(edgeMap.FindKey(edgeIndex + 1)));
}

void KernelAdapter::SilenceStdoutDiagnostics() {
    auto messenger = Message::DefaultMessenger();
    if (!messenger.IsNull()) {
        messenger->RemovePrinters(STANDARD_TYPE(Message_PrinterOStream));
        messenger->AddPrinter(new Message_PrinterOStream("cerr", true, Message_Warning));
    }
}

} // namespace spark3d::kernel
