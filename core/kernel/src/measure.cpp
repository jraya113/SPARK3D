#include "spark3d/kernel/measure.hpp"

#include "spark3d/kernel/mass_properties.hpp"
#include "occt_helpers.hpp"
#include "shape_impl.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRep_Tool.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <GeomAbs_CurveType.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Ax1.hxx>
#include <gp_Circ.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Lin.hxx>
#include <gp_Mat.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

namespace spark3d::kernel {

namespace {

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr double kParallel = 1.0e-7; // Radians

/// The part of an item that angles and center distances are measured from.
struct Frame {
    std::optional<gp_Dir> direction; // A line, or the normal of a plane or circle
    bool isPlane = false;
    std::optional<gp_Ax1> axis;   // Of a cylinder, cone or torus
    std::optional<gp_Pnt> center; // Of a circle or sphere
};

Result<Shape> ShapeOf(const MeasuredItem& item) {
    switch (item.kind) {
    case MeasuredItem::Kind::Face:
        return KernelAdapter::GetFaceSubShape(item.body, item.index);
    case MeasuredItem::Kind::Edge:
        return KernelAdapter::GetEdgeSubShape(item.body, item.index);
    case MeasuredItem::Kind::Vertex: {
        const auto corners = SubShapes(UnwrapShape(item.body), TopAbs_VERTEX);
        return item.index >= 0 && item.index < corners.Extent() ? Result<Shape>::Success(WrapShape(corners.FindKey(item.index + 1)))
                                                                : Result<Shape>::Failure("The corner point no longer exists");
    }
    case MeasuredItem::Kind::Body:
        break;
    }
    return item.body ? Result<Shape>::Success(item.body) : Result<Shape>::Failure("There is nothing to measure");
}

Frame FrameOf(const MeasuredItem& item, const TopoDS_Shape& shape) {
    Frame out;
    if (item.kind == MeasuredItem::Kind::Edge) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        if (curve.GetType() == GeomAbs_Line) {
            out.direction = curve.Line().Direction();
        } else if (curve.GetType() == GeomAbs_Circle) {
            out.center = curve.Circle().Location();
            out.direction = curve.Circle().Axis().Direction();
            out.isPlane = true;
        }
    } else if (item.kind == MeasuredItem::Kind::Vertex) {
        out.center = BRep_Tool::Pnt(TopoDS::Vertex(shape));
    } else if (item.kind == MeasuredItem::Kind::Face) {
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        switch (surface.GetType()) {
        case GeomAbs_Plane:
            out.direction = surface.Plane().Axis().Direction();
            out.isPlane = true;
            break;
        case GeomAbs_Cylinder:
            out.axis = surface.Cylinder().Axis();
            break;
        case GeomAbs_Cone:
            out.axis = surface.Cone().Axis();
            break;
        case GeomAbs_Torus:
            out.axis = surface.Torus().Axis();
            break;
        case GeomAbs_Sphere:
            out.center = surface.Sphere().Location();
            break;
        default:
            break;
        }
        if (out.axis) {
            out.direction = out.axis->Direction();
        }
    }
    return out;
}

std::optional<double> AngleBetween(const Frame& a, const Frame& b) {
    if (!a.direction || !b.direction) {
        return std::nullopt;
    }
    double angle = a.direction->Angle(*b.direction);
    angle = std::min(angle, std::numbers::pi - angle);
    // A plane is described by its normal, so a line lies in it at a right angle to that.
    return (a.isPlane == b.isPlane ? angle : std::numbers::pi / 2.0 - angle) * kDegrees;
}

double DistanceToLine(const gp_Ax1& axis, const gp_Pnt& point) {
    return gp_Lin(axis).Distance(point);
}

std::optional<double> CenterDistance(const Frame& a, const Frame& b) {
    if (a.center && b.center) {
        return a.center->Distance(*b.center);
    }
    if (a.axis && b.axis) {
        // Axes that are not parallel have no single distance that means anything for a drawing.
        return a.axis->IsParallel(*b.axis, kParallel)
                   ? std::optional(DistanceToLine(*a.axis, b.axis->Location()))
                   : std::nullopt;
    }
    if (a.axis && b.center) {
        return DistanceToLine(*a.axis, *b.center);
    }
    if (a.center && b.axis) {
        return DistanceToLine(*b.axis, *a.center);
    }
    return std::nullopt;
}

double LengthOf(const TopoDS_Shape& shape) {
    GProp_GProps lines;
    BRepGProp::LinearProperties(shape, lines);
    return lines.Mass();
}

double AreaOf(const TopoDS_Shape& shape) {
    return std::abs(SurfaceProperties(shape).Mass());
}

template <typename T, typename Action>
Result<T> Guarded(const Action& action) {
    try {
        return action();
    } catch (const Standard_Failure& ex) {
        return Result<T>::Failure(std::string("Measure: ") + (ex.what() ? ex.what() : "geometry kernel error"));
    }
}

} // namespace

Result<BodyMass> MeasureMass(const Shape& body) {
    if (!body) {
        return Result<BodyMass>::Failure("There is nothing to measure");
    }
    try {
        const auto& shape = UnwrapShape(body);
        const auto whole = VolumeProperties(shape);
        // A body that is inside out has a negative volume, and all its moments are negative too.
        const double sign = whole.Mass() < 0.0 ? -1.0 : 1.0;
        BodyMass out;
        out.volume = sign * whole.Mass();
        out.area = SurfaceProperties(shape).Mass();
        if (out.volume <= 1.0e-9) {
            return Result<BodyMass>::Failure("The body is not closed, so it has no volume");
        }
        const gp_Pnt center = whole.CentreOfMass();
        out.center = {center.X(), center.Y(), center.Z()};
        const gp_Mat around = whole.MatrixOfInertia(); // Around the center of mass
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                out.inertia[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = sign * around.Value(i + 1, j + 1);
            }
        }
        return Result<BodyMass>::Success(out);
    } catch (const Standard_Failure& ex) {
        return Result<BodyMass>::Failure(std::string("The body could not be measured: ") + ex.what());
    }
}

Result<MeasuredItem> CopyForMeasuring(const MeasuredItem& item) {
    return Guarded<MeasuredItem>([&] {
        const auto found = ShapeOf(item);
        if (!found) {
            return Result<MeasuredItem>::Failure(found.error);
        }
        // A mesh has nothing but its triangles.
        BRepBuilderAPI_Copy copy(UnwrapShape(found.value), true, IsMesh(found.value));
        if (!copy.IsDone() || copy.Shape().IsNull()) {
            return Result<MeasuredItem>::Failure("The item could not be copied");
        }
        return Result<MeasuredItem>::Success({WrapShape(copy.Shape()), item.kind, item.kind == MeasuredItem::Kind::Body ? -1 : 0});
    });
}

Result<ItemSize> MeasureSize(const MeasuredItem& item) {
    return Guarded<ItemSize>([&] {
        const auto found = ShapeOf(item);
        if (!found) {
            return Result<ItemSize>::Failure(found.error);
        }
        const TopoDS_Shape shape = UnwrapShape(found.value);
        ItemSize out;
        if (item.kind == MeasuredItem::Kind::Face && IsMesh(found.value)) {
            out.area = AreaOf(shape);
            return Result<ItemSize>::Success(out);
        }
        switch (item.kind) {
        case MeasuredItem::Kind::Body: {
            out.volume = std::abs(VolumeProperties(shape).Mass());
            out.area = AreaOf(shape);
            if (const auto box = KernelAdapter::ComputeBoundingBox(item.body)) {
                out.box = box.value;
            }
            break;
        }
        case MeasuredItem::Kind::Face: {
            out.area = AreaOf(shape);
            const BRepAdaptor_Surface surface(TopoDS::Face(shape));
            if (surface.GetType() == GeomAbs_Plane) {
                out.perimeter = LengthOf(shape);
            } else if (surface.GetType() == GeomAbs_Cylinder) {
                out.radius = surface.Cylinder().Radius();
            } else if (surface.GetType() == GeomAbs_Sphere) {
                out.radius = surface.Sphere().Radius();
            }
            break;
        }
        case MeasuredItem::Kind::Edge: {
            out.length = LengthOf(shape);
            const BRepAdaptor_Curve curve(TopoDS::Edge(shape));
            if (curve.GetType() == GeomAbs_Circle) {
                out.radius = curve.Circle().Radius();
                const double turned = std::abs(curve.LastParameter() - curve.FirstParameter()) * kDegrees;
                if (turned < 360.0 - 1.0e-6) {
                    out.arcDegrees = turned;
                }
            }
            break;
        }
        case MeasuredItem::Kind::Vertex: {
            const gp_Pnt at = BRep_Tool::Pnt(TopoDS::Vertex(shape));
            out.position = Vec3{at.X(), at.Y(), at.Z()};
            break;
        }
        }
        return Result<ItemSize>::Success(out);
    });
}

Result<Separation> MeasureSeparation(const MeasuredItem& a, const MeasuredItem& b) {
    return Guarded<Separation>([&] {
        const auto first = ShapeOf(a);
        const auto second = ShapeOf(b);
        if (!first || !second) {
            return Result<Separation>::Failure(first ? second.error : first.error);
        }
        if (IsMesh(first.value) || IsMesh(second.value)) {
            return Result<Separation>::Failure("Distances to a mesh cannot be measured. Convert it to a solid first");
        }
        const TopoDS_Shape shapeA = UnwrapShape(first.value);
        const TopoDS_Shape shapeB = UnwrapShape(second.value);
        BRepExtrema_DistShapeShape nearest(shapeA, shapeB);
        if (!nearest.IsDone() || nearest.NbSolution() < 1) {
            return Result<Separation>::Failure("The distance could not be measured");
        }
        const gp_Pnt from = nearest.PointOnShape1(1);
        const gp_Pnt to = nearest.PointOnShape2(1);
        const Frame frameA = FrameOf(a, shapeA);
        const Frame frameB = FrameOf(b, shapeB);
        Separation out;
        out.distance = nearest.Value();
        out.from = {from.X(), from.Y(), from.Z()};
        out.to = {to.X(), to.Y(), to.Z()};
        out.angleDegrees = AngleBetween(frameA, frameB);
        out.centerDistance = CenterDistance(frameA, frameB);
        return Result<Separation>::Success(out);
    });
}

} // namespace spark3d::kernel
