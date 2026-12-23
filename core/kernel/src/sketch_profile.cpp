#include "spark3d/kernel/sketch_profile.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BOPAlgo_Tools.hxx>
#include <BOPTools_AlgoTools3D.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <BndLib_Add2dCurve.hxx>
#include <Bnd_Box2d.hxx>
#include <GProp_GProps.hxx>
#include <Geom2dAPI_InterCurveCurve.hxx>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2dAPI_ProjectPointOnCurve.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_Circle.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom2d_Ellipse.hxx>
#include <Geom2d_Line.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <ElSLib.hxx>
#include <GeomAPI.hxx>
#include <Geom_Curve.hxx>
#include <Geom_Plane.hxx>
#include <IntTools_Context.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_HArray1.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Precision.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Ax22d.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Dir2d.hxx>
#include <gp_Elips2d.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Vec.hxx>
#include <gp_Vec2d.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::kernel {

namespace {

constexpr double kMinSize = 1.0e-6;
constexpr double kOnCurve = 1.0e-5; // How far a border may lie from the curve that it follows

gp_Pnt2d ToPoint(const Vec2& p) {
    return {p.u, p.v};
}
double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

/// The points without those that repeat the one before.
std::vector<Vec2> Distinct(const std::vector<Vec2>& points) {
    std::vector<Vec2> distinct;
    for (const auto& at : points) {
        if (distinct.empty() || Distance(distinct.back(), at) > kMinSize) {
            distinct.push_back(at);
        }
    }
    return distinct;
}

/// Null when the curve has no length.
Handle(Geom2d_Curve) ToGeometry(const ProfileCurve& c) {
    const std::size_t needed = c.kind == SketchCurveKind::Circle ? 1
                               : c.kind == SketchCurveKind::Arc  ? 3
                                                                 : 2;
    if (c.points.size() < needed) {
        return {};
    }
    const auto& p = c.points;
    switch (c.kind) {
    case SketchCurveKind::Line:
        if (Distance(p[0], p[1]) < kMinSize) {
            return {};
        }
        return new Geom2d_TrimmedCurve(
            new Geom2d_Line(ToPoint(p[0]), gp_Dir2d(p[1].u - p[0].u, p[1].v - p[0].v)), 0.0,
            Distance(p[0], p[1]));
    case SketchCurveKind::Circle:
        if (c.radius < kMinSize) {
            return {};
        }
        return new Geom2d_Circle(gp_Ax22d(ToPoint(p[0]), gp_Dir2d(1.0, 0.0)), c.radius);
    case SketchCurveKind::Arc: {
        const double radius = Distance(p[0], p[1]);
        if (radius < kMinSize || Distance(p[1], p[2]) < kMinSize) {
            return {};
        }
        const auto angle = [&](const Vec2& at) { return std::atan2(at.v - p[0].v, at.u - p[0].u); };
        const double start = angle(p[1]);
        double end = angle(p[2]);
        if (end <= start) {
            end += 2.0 * std::numbers::pi;
        }
        const Handle(Geom2d_Circle) circle =
            new Geom2d_Circle(gp_Ax22d(ToPoint(p[0]), gp_Dir2d(1.0, 0.0)), radius);
        return new Geom2d_TrimmedCurve(circle, start, end);
    }
    case SketchCurveKind::Ellipse: {
        const double other = Distance(p[0], p[1]);
        if (other < kMinSize || c.radius < kMinSize) {
            return {};
        }
        const gp_Dir2d along(p[1].u - p[0].u, p[1].v - p[0].v);
        const gp_Dir2d across(-along.Y(), along.X());
        // OCCT wants the longer half axis first.
        return new Geom2d_Ellipse(other >= c.radius
                                      ? gp_Elips2d(gp_Ax22d(ToPoint(p[0]), along, across), other, c.radius)
                                      : gp_Elips2d(gp_Ax22d(ToPoint(p[0]), across, along.Reversed()), c.radius, other));
    }
    case SketchCurveKind::Spline: {
        std::vector<Vec2> distinct = Distinct(p);
        const bool closed = distinct.size() > 3 && Distance(distinct.front(), distinct.back()) < kMinSize;
        if (closed) {
            distinct.pop_back();
        }
        if (distinct.size() < 2) {
            return {};
        }
        const Handle(NCollection_HArray1<gp_Pnt2d>) through =
            new NCollection_HArray1<gp_Pnt2d>(1, static_cast<int>(distinct.size()));
        for (std::size_t i = 0; i < distinct.size(); ++i) {
            through->SetValue(static_cast<int>(i) + 1, ToPoint(distinct[i]));
        }
        Geom2dAPI_Interpolate interpolate(through, closed, kMinSize);
        interpolate.Perform();
        if (!interpolate.IsDone()) {
            return {};
        }
        return Handle(Geom2d_Curve)(interpolate.Curve());
    }
    case SketchCurveKind::ControlSpline: {
        const std::vector<Vec2> distinct = Distinct(p);
        const int count = static_cast<int>(distinct.size());
        if (count < 2) {
            return {};
        }
        NCollection_Array1<gp_Pnt2d> poles(1, count);
        for (int i = 0; i < count; ++i) {
            poles.SetValue(i + 1, ToPoint(distinct[static_cast<std::size_t>(i)]));
        }
        const int degree = std::min(3, count - 1);
        const int knotCount = count - degree + 1;
        NCollection_Array1<double> knots(1, knotCount);
        NCollection_Array1<int> multiplicities(1, knotCount);
        for (int i = 1; i <= knotCount; ++i) {
            knots.SetValue(i, i - 1.0);
            multiplicities.SetValue(i, i == 1 || i == knotCount ? degree + 1 : 1);
        }
        return new Geom2d_BSplineCurve(poles, knots, multiplicities, degree);
    }
    }
    return {};
}

/// Every edge that has a loose end, or that hangs on one, is left out: it cannot bound a face.
TopoDS_Compound WithoutLooseEnds(const TopoDS_Shape& wires) {
    ShapeMap edges;
    TopExp::MapShapes(wires, TopAbs_EDGE, edges);
    std::vector<bool> keep(static_cast<std::size_t>(edges.Extent()) + 1, true);
    for (bool changed = true; changed;) {
        changed = false;
        NCollection_IndexedDataMap<TopoDS_Shape, int, TopTools_ShapeMapHasher> uses;
        const auto endsOf = [&](int i) {
            TopoDS_Vertex a;
            TopoDS_Vertex b;
            TopExp::Vertices(TopoDS::Edge(edges.FindKey(i)), a, b);
            return std::pair(a, b);
        };
        for (int i = 1; i <= edges.Extent(); ++i) {
            if (!keep[static_cast<std::size_t>(i)]) {
                continue;
            }
            const auto [a, b] = endsOf(i);
            for (const auto& vertex : {a, b}) {
                if (int* count = uses.ChangeSeek(vertex)) {
                    ++*count;
                } else {
                    uses.Add(vertex, 1);
                }
            }
        }
        for (int i = 1; i <= edges.Extent(); ++i) {
            if (!keep[static_cast<std::size_t>(i)]) {
                continue;
            }
            const auto [a, b] = endsOf(i);
            if (uses.FindFromKey(a) < 2 || uses.FindFromKey(b) < 2) {
                keep[static_cast<std::size_t>(i)] = false;
                changed = true;
            }
        }
    }
    BRep_Builder builder;
    TopoDS_Compound kept;
    builder.MakeCompound(kept);
    for (int i = 1; i <= edges.Extent(); ++i) {
        if (keep[static_cast<std::size_t>(i)]) {
            builder.Add(kept, edges.FindKey(i));
        }
    }
    return kept;
}

/// A face with the outer loop of `face` and without its holes.
TopoDS_Face Filled(const TopoDS_Face& face, const gp_Pln& plane) {
    return BRepBuilderAPI_MakeFace(plane, BRepTools::OuterWire(face), true).Face();
}

/// True when `inner` lies within the outer loop of `outer`. The two must not overlap partly.
bool Encloses(const TopoDS_Face& outer, const TopoDS_Face& inner, const gp_Pln& plane) {
    const TopoDS_Face filled = Filled(outer, plane);
    const BRepTopAdaptor_FClass2d classifier(filled, Precision::Confusion());
    // A point on the loop of `inner` may touch `outer`, so ask at several places.
    ShapeMap edges;
    TopExp::MapShapes(BRepTools::OuterWire(inner), TopAbs_EDGE, edges);
    for (int i = 1; i <= edges.Extent(); ++i) {
        double first = 0.0;
        double last = 0.0;
        const auto curve = BRep_Tool::Curve(TopoDS::Edge(edges.FindKey(i)), first, last);
        if (curve.IsNull()) {
            continue;
        }
        for (const double t : {0.31, 0.5, 0.77}) {
            double u = 0.0;
            double v = 0.0;
            ElSLib::Parameters(plane, curve->Value(first + t * (last - first)), u, v);
            const auto state = classifier.Perform(gp_Pnt2d(u, v));
            if (state != TopAbs_ON) {
                return state == TopAbs_IN;
            }
        }
    }
    return false;
}

gp_Pln PlaneOf(const Plane3& plane) {
    return gp_Ax3(ToPoint(plane.origin), ToDirection(plane.normal), ToDirection(plane.xDir));
}

template <typename T>
Result<T> NotClosed() {
    return Result<T>::Failure("The sketch has no closed profile. Connect the ends of its lines");
}

TopoDS_Edge EdgeOf(const ProfileCurve& curve, const gp_Pln& surface) {
    const auto geometry = ToGeometry(curve);
    if (geometry.IsNull()) {
        return {};
    }
    return BRepBuilderAPI_MakeEdge(GeomAPI::To3d(geometry, surface)).Edge();
}

/// The same face, or its back when that one faces the way of the plane.
TopoDS_Face Facing(const TopoDS_Face& face, const gp_Pln& surface) {
    const Handle(Geom_Plane) found = Handle(Geom_Plane)::DownCast(BRep_Tool::Surface(face));
    if (found.IsNull()) {
        return face;
    }
    gp_Dir normal = found->Pln().Axis().Direction();
    if (face.Orientation() == TopAbs_REVERSED) {
        normal.Reverse();
    }
    return normal.Dot(surface.Axis().Direction()) < 0.0 ? TopoDS::Face(face.Reversed()) : face;
}

/// The smallest areas that the curves enclose, without overlaps. They all face the way of the plane.
std::vector<TopoDS_Face> RegionsOf(const std::vector<ProfileCurve>& curves, const Plane3& plane) {
    const gp_Pln surface = PlaneOf(plane);
    BRep_Builder builder;
    TopoDS_Compound edges;
    builder.MakeCompound(edges);
    for (const auto& curve : curves) {
        if (const TopoDS_Edge edge = EdgeOf(curve, surface); !edge.IsNull()) {
            builder.Add(edges, edge);
        }
    }
    TopoDS_Shape split;
    TopoDS_Shape loops;
    TopoDS_Shape regions;
    if (BOPAlgo_Tools::EdgesToWires(edges, split) != 0 ||
        BOPAlgo_Tools::EdgesToWires(WithoutLooseEnds(split), loops, true) != 0 ||
        !BOPAlgo_Tools::WiresToFaces(loops, regions)) {
        return {};
    }
    ShapeMap faces;
    TopExp::MapShapes(regions, TopAbs_FACE, faces);
    std::vector<TopoDS_Face> out;
    for (int i = 1; i <= faces.Extent(); ++i) {
        out.push_back(Facing(TopoDS::Face(faces.FindKey(i)), surface));
    }
    return out;
}

/// True for a region that an even number of the others lie around, so that the whole profile fills it.
bool IsFilled(const std::vector<TopoDS_Face>& regions, std::size_t index, const gp_Pln& surface) {
    int around = 0;
    for (std::size_t i = 0; i < regions.size(); ++i) {
        if (i != index && Encloses(regions[i], regions[index], surface)) {
            ++around;
        }
    }
    return around % 2 == 0;
}

/// A curve that may bound an area, with the box around it.
struct BoundingCurve {
    Handle(Geom2d_Curve) curve;
    Bnd_Box2d box;
    int index = 0; // In the profile
};

std::vector<BoundingCurve> BoundingCurvesOf(const std::vector<ProfileCurve>& curves) {
    std::vector<BoundingCurve> out;
    for (std::size_t i = 0; i < curves.size(); ++i) {
        BoundingCurve next;
        next.curve = ToGeometry(curves[i]);
        if (next.curve.IsNull()) {
            continue;
        }
        next.index = static_cast<int>(i);
        BndLib_Add2dCurve::Add(next.curve, next.curve->FirstParameter(), next.curve->LastParameter(), kOnCurve, next.box);
        out.push_back(std::move(next));
    }
    return out;
}

/// Which curves bound a face, and on which side of them it lies.
std::vector<AreaBorder> BorderOf(const TopoDS_Face& face, const gp_Pln& plane, const std::vector<BoundingCurve>& sources) {
    std::vector<AreaBorder> border;
    for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
        const TopoDS_Edge& edge = TopoDS::Edge(it.Current());
        double first = 0.0;
        double last = 0.0;
        const auto curve = BRep_Tool::Curve(edge, first, last);
        if (curve.IsNull()) {
            continue;
        }
        gp_Pnt middle;
        gp_Vec way;
        curve->D1(0.5 * (first + last), middle, way);
        if (edge.Orientation() == TopAbs_REVERSED) {
            way.Reverse(); // The face lies on the left of its border, seen from its front.
        }
        double u = 0.0;
        double v = 0.0;
        ElSLib::Parameters(plane, middle, u, v);
        const gp_Pnt2d at(u, v);
        const gp_Vec2d along(way.Dot(gp_Vec(plane.XAxis().Direction())), way.Dot(gp_Vec(plane.YAxis().Direction())));
        for (const auto& source : sources) {
            if (source.box.IsOut(at)) {
                continue;
            }
            const Geom2dAPI_ProjectPointOnCurve nearest(at, source.curve);
            if (nearest.NbPoints() == 0 || nearest.LowerDistance() > kOnCurve) {
                continue;
            }
            gp_Pnt2d touch;
            gp_Vec2d drawn;
            source.curve->D1(nearest.LowerDistanceParameter(), touch, drawn);
            const AreaBorder found{source.index, drawn.Dot(along) > 0.0};
            if (std::find(border.begin(), border.end(), found) == border.end()) {
                border.push_back(found);
            }
        }
    }
    std::sort(border.begin(), border.end());
    return border;
}

std::optional<Vec2> PointInside(const TopoDS_Face& face, const gp_Pln& plane) {
    gp_Pnt at;
    gp_Pnt2d onFace;
    const Handle(IntTools_Context) context = new IntTools_Context();
    if (BOPTools_AlgoTools3D::PointInFace(face, at, onFace, context) != 0) {
        return std::nullopt;
    }
    Vec2 out;
    ElSLib::Parameters(plane, at, out.u, out.v);
    return out;
}

double SizeOf(const TopoDS_Face& face) {
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(face, properties);
    return std::abs(properties.Mass());
}

} // namespace

std::vector<Vec2> IntersectCurves(const ProfileCurve& a, const ProfileCurve& b) {
    std::vector<Vec2> out;
    try {
        const auto first = ToGeometry(a);
        const auto second = ToGeometry(b);
        if (first.IsNull() || second.IsNull()) {
            return out;
        }
        const Geom2dAPI_InterCurveCurve crossing(first, second, 1.0e-7);
        for (int i = 1; i <= crossing.NbPoints(); ++i) {
            const gp_Pnt2d p = crossing.Point(i);
            out.push_back({p.X(), p.Y()});
        }
    } catch (const Standard_Failure&) {
        out.clear();
    }
    return out;
}

std::vector<Vec2> SampleCurve(const ProfileCurve& curve, int segments) {
    if (curve.kind == SketchCurveKind::Line) {
        return curve.points;
    }
    std::vector<Vec2> out;
    try {
        const auto geometry = ToGeometry(curve);
        if (geometry.IsNull()) {
            return curve.points;
        }
        if (curve.kind == SketchCurveKind::Spline || curve.kind == SketchCurveKind::ControlSpline) {
            segments = std::max(segments, 4 * (static_cast<int>(curve.points.size()) - 1)); // It can turn at each point.
        }
        const double first = geometry->FirstParameter();
        const double step = (geometry->LastParameter() - first) / segments;
        for (int i = 0; i <= segments; ++i) {
            const gp_Pnt2d p = geometry->Value(first + step * i);
            out.push_back({p.X(), p.Y()});
        }
    } catch (const Standard_Failure&) {
        return curve.points;
    }
    return out;
}

TopoDS_Edge MakeCurveEdge(const ProfileCurve& curve, const Plane3& plane) {
    return EdgeOf(curve, PlaneOf(plane));
}

Result<Shape> MakeProfileFaces(const std::vector<ProfileCurve>& curves, const Plane3& plane) {
    return Guarded("The profile could not be built", [&]() -> Result<Shape> {
        const gp_Pln surface = PlaneOf(plane);
        const auto regions = RegionsOf(curves, plane);
        std::vector<Shape> filled;
        for (std::size_t i = 0; i < regions.size(); ++i) {
            if (IsFilled(regions, i, surface)) {
                filled.push_back(WrapShape(regions[i]));
            }
        }
        return filled.empty() ? NotClosed<Shape>() : JoinAreas(filled);
    });
}

Result<std::vector<ProfileArea>> FindProfileAreas(const std::vector<ProfileCurve>& curves, const Plane3& plane) {
    using Out = Result<std::vector<ProfileArea>>;
    return Guarded("The areas of the profile could not be found", [&]() -> Out {
        std::vector<ProfileArea> areas;
        const std::vector<BoundingCurve> sources = BoundingCurvesOf(curves);
        const auto regions = RegionsOf(curves, plane);
        for (std::size_t i = 0; i < regions.size(); ++i) {
            const TopoDS_Face& face = regions[i];
            ProfileArea area;
            area.filled = IsFilled(regions, i, PlaneOf(plane));
            area.face = WrapShape(face);
            const auto inside = PointInside(face, PlaneOf(plane));
            if (!inside) {
                continue; // Thinner than anything that can be built
            }
            area.inside = *inside;
            area.size = SizeOf(face);
            area.border = BorderOf(face, PlaneOf(plane), sources);
            areas.push_back(std::move(area));
        }
        return areas.empty() ? NotClosed<std::vector<ProfileArea>>() : Out::Success(std::move(areas));
    });
}

bool IsInArea(const Shape& area, const Plane3& plane, const Vec2& point) {
    try {
        const TopoDS_Face face = TopoDS::Face(UnwrapShape(area));
        const Handle(Geom_Plane) surface = Handle(Geom_Plane)::DownCast(BRep_Tool::Surface(face));
        if (surface.IsNull()) {
            return false;
        }
        double u = 0.0;
        double v = 0.0;
        ElSLib::Parameters(surface->Pln(), ElSLib::Value(point.u, point.v, PlaneOf(plane)), u, v);
        const BRepTopAdaptor_FClass2d classifier(face, Precision::Confusion());
        return classifier.Perform(gp_Pnt2d(u, v)) != TopAbs_OUT;
    } catch (const Standard_Failure&) {
        return false;
    }
}

Result<Shape> JoinAreas(const std::vector<Shape>& faces) {
    return Guarded("The areas could not be joined", [&]() -> Result<Shape> {
        BRep_Builder builder;
        TopoDS_Compound all;
        builder.MakeCompound(all);
        for (const auto& face : faces) {
            builder.Add(all, UnwrapShape(face));
        }
        ShapeUpgrade_UnifySameDomain unify(all, true, true, false);
        unify.Build();
        return Result<Shape>::Success(WrapShape(unify.Shape()));
    });
}

Result<Shape> ExtrudeFaces(const Shape& faces, const Vec3& path) {
    return Guarded("The profile could not be extruded", [&]() -> Result<Shape> {
        const gp_Vec along(path.x, path.y, path.z);
        if (along.Magnitude() < kMinSize) {
            return Result<Shape>::Failure("The extrusion distance must be positive");
        }
        BRepPrimAPI_MakePrism prism(UnwrapShape(faces), along);
        return UniteSolids({WrapShape(prism.Shape())});
    });
}

Result<Shape> RevolveFaces(const Shape& faces, const Axis3& axis, double angleDegrees) {
    return Guarded("The profile could not be revolved", [&]() -> Result<Shape> {
        if (angleDegrees < 1.0e-3 || angleDegrees > 360.0 + 1.0e-9) {
            return Result<Shape>::Failure("The angle must be between 0 and 360 degrees");
        }
        const gp_Ax1 around(ToPoint(axis.origin), ToDirection(axis.direction));

        // Solids that cross their own axis overlap themselves, so the profile must keep to one side.
        ShapeMap edges;
        TopExp::MapShapes(UnwrapShape(faces), TopAbs_EDGE, edges);
        ShapeMap parts;
        TopExp::MapShapes(UnwrapShape(faces), TopAbs_FACE, parts);
        if (parts.IsEmpty()) {
            return Result<Shape>::Failure("There is no profile to revolve");
        }
        const Handle(Geom_Plane) base =
            Handle(Geom_Plane)::DownCast(BRep_Tool::Surface(TopoDS::Face(parts.FindKey(1))));
        if (base.IsNull()) {
            return Result<Shape>::Failure("The profile is not flat");
        }
        const gp_Vec side = gp_Vec(base->Pln().Axis().Direction()).Crossed(gp_Vec(around.Direction()));
        double low = 0.0;
        double high = 0.0;
        for (int i = 1; i <= edges.Extent(); ++i) {
            double first = 0.0;
            double last = 0.0;
            const auto curve = BRep_Tool::Curve(TopoDS::Edge(edges.FindKey(i)), first, last);
            for (int k = 0; !curve.IsNull() && k <= 64; ++k) {
                const gp_Pnt at = curve->Value(first + (last - first) * k / 64.0);
                const double distance = gp_Vec(around.Location(), at).Dot(side);
                low = std::min(low, distance);
                high = std::max(high, distance);
            }
        }
        if (low < -1.0e-5 && high > 1.0e-5) {
            return Result<Shape>::Failure(
                "The axis runs through the profile. Keep the profile on one side of it");
        }
        BRepPrimAPI_MakeRevol revol(UnwrapShape(faces), around,
                                    std::min(angleDegrees, 360.0) * std::numbers::pi / 180.0);
        return UniteSolids({WrapShape(revol.Shape())});
    });
}

} // namespace spark3d::kernel
