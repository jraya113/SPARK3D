#include "spark3d/kernel/kernel_adapter.hpp"

#include "kernel_helpers.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <cstddef>
#include <vector>

namespace spark3d::kernel {

using namespace detail;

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
            const gp_Pnt pa = ToPoint(points[i]);
            const gp_Pnt pb = ToPoint(points[(i + 1) % points.size()]);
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
        BRepPrimAPI_MakeBox builder(ToPoint(origin), dx, dy, dz);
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
        BRepPrimAPI_MakeSphere builder(ToPoint(center), radius);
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

} // namespace spark3d::kernel
