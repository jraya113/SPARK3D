#include "spark3d/kernel/outline_solids.hpp"

#include "occt_helpers.hpp"

#include <Adaptor3d_CurveOnSurface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFill.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2dAdaptor_Curve.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_Circle.hxx>
#include <Geom2d_Line.hxx>
#include <GeomAdaptor_Surface.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomLib.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Circle.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_Line.hxx>
#include <Geom_Plane.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_Array2.hxx>
#include <NCollection_HArray1.hxx>
#include <NCollection_List.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax22d.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;
constexpr double kDegree = std::numbers::pi / 180.0;
constexpr double kTurn = 2.0 * std::numbers::pi;
constexpr double kTurnPerSection = 12.0; // Degrees. Keeps a twisted face within 0.1 % of a tooth.
constexpr double kJoin = 1.0e-7;         // How closely the edges that are built by hand meet
constexpr double kLift = 1.0e-7;         // How closely a curve in space follows the one on its cone

const Plane3 kUprightPlane{{}, {0.0, -1.0, 0.0}, {1.0, 0.0, 0.0}}; // u is X and v is Z

TopoDS_Wire WireOf(const std::vector<ProfileCurve>& outline, const Plane3& plane = {}) {
    NCollection_List<TopoDS_Shape> edges;
    for (const auto& curve : outline) {
        if (const TopoDS_Edge edge = MakeCurveEdge(curve, plane); !edge.IsNull()) {
            edges.Append(edge);
        }
    }
    BRepBuilderAPI_MakeWire wire;
    wire.Add(edges);
    return wire.IsDone() && wire.Wire().Closed() ? wire.Wire() : TopoDS_Wire();
}

/// A cone around the Z axis. Along it, `v` is 0 at `height` and grows upwards.
struct Cone {
    Handle(Geom_ConicalSurface) surface;
    double height = 0.0;
    double slope = 0.0; // Away from the axis, in radians

    double Along(double z) const { return (z - height) / std::cos(slope); }
};

/// One part of the outline of ExtrudeTowardsOrigin.
struct Stretch {
    bool isArc = false;
    std::vector<double> angles; // Around the axis, going on from the part before
    std::vector<double> radii;  // In the plane of the outline
};
/// What is built from it. Of each pair, the first is at the large end and the second at the small one.
struct Rim {
    double from = 0.0; // Parameters of the curves
    double to = 0.0;
    double reach = 0.0; // From the origin to the start at the large end
    double tolerance = kJoin;
    Handle(Geom_Curve) curves[2];
    Handle(Geom2d_Curve) onEnd[2];
    Handle(Geom2d_Curve) onSide[2];
    Handle(Geom_Surface) side;
    TopoDS_Vertex corners[2]; // Where the part starts
    TopoDS_Edge edges[2];
    TopoDS_Edge up; // From the small end to the large one, at the start
};

Out Checked(const TopoDS_Shape& shape) {
    if (shape.IsNull() || shape.ShapeType() != TopAbs_SOLID) {
        return Out::Failure("The outline does not make a solid");
    }
    TopoDS_Solid solid = TopoDS::Solid(shape);
    BRepLib::OrientClosedSolid(solid);
    return BRepCheck_Analyzer(solid, true).IsValid() ? Out::Success(WrapShape(solid))
                                                    : Out::Failure("The sides of the outline cross each other");
}

} // namespace

Result<Shape> ExtrudeOutline(const std::vector<ProfileCurve>& outline, double height, double turnDegrees) {
    return Guarded("The outline could not be extruded", [&]() -> Out {
        const TopoDS_Wire wire = WireOf(outline);
        if (wire.IsNull()) {
            return Out::Failure("The outline is not closed");
        }
        if (std::abs(turnDegrees) < 1.0e-9) {
            const TopoDS_Face face = BRepBuilderAPI_MakeFace(wire, true).Face();
            return Checked(BRepPrimAPI_MakePrism(face, gp_Vec(0.0, 0.0, height)).Shape());
        }
        const int steps = std::max(3, static_cast<int>(std::ceil(std::abs(turnDegrees) / kTurnPerSection)));
        BRepOffsetAPI_ThruSections loft(true, false, 1.0e-5);
        loft.CheckCompatibility(false); // The sections have the same edges in the same order.
        for (int i = 0; i <= steps; ++i) {
            const double part = static_cast<double>(i) / steps;
            gp_Trsf turn;
            turn.SetRotation(gp_Ax1(gp_Pnt(), gp_Dir(0.0, 0.0, 1.0)), turnDegrees * kDegree * part);
            gp_Trsf lift;
            lift.SetTranslation(gp_Vec(0.0, 0.0, height * part));
            loft.AddWire(TopoDS::Wire(BRepBuilderAPI_Transform(wire, lift * turn, true).Shape()));
        }
        loft.Build();
        return loft.IsDone() ? Checked(loft.Shape()) : Out::Failure("The outline could not be twisted");
    });
}

namespace {

/// Extrudes an outline that gets smaller towards the origin
class NarrowedExtrusion {
public:
    NarrowedExtrusion(const std::vector<ProfileCurve>& outline, double outlineHeight, const Vec2& outer, const Vec2& inner,
                      double share)
        : outline_(outline), outlineHeight_(outlineHeight), outer_(outer), inner_(inner), share_(share) {}

    Result<Shape> Run();

private:
    double Onwards(const Vec2& p);
    std::string DivideOutline();
    gp_Ax3 Frame(double height);
    /// A cone around the Z axis through two points. Along it, `v` is 0 at the first point.
    Cone ConeThrough(const Vec2& a, const Vec2& b);
    Vec2 OnEnd(double radius);
    gp_Pnt InSpace(const Vec2& p, double turned);
    static Geom2d_Line* FlatLine(double v);
    std::string MakeRims();
    /// The straight edges from the small end to the large one, between the parts of the outline.
    Handle(Geom2d_Curve) UpSide(const Rim& rim, const Rim& corner, double place);
    TopoDS_Edge EdgeBetween(const Handle(Geom_Curve) & curve, const TopoDS_Vertex& from, const TopoDS_Vertex& to, double tolerance);
    void MakeEdges();
    void MakeFaces();

    const std::vector<ProfileCurve>& outline_;
    double outlineHeight_;
    const Vec2& outer_;
    const Vec2& inner_;
    double share_;
    std::vector<Stretch> stretches_;
    double angle_ = 0.0;
    bool isFirst_ = true;
    double start_ = 0.0;
    gp_Dir up_;
    gp_Dir ahead_;
    Vec2 across_;
    std::array<Cone, 2> ends_;
    std::array<double, 2> scales_;
    gp_Trsf smaller_;
    BRep_Builder builder_;
    int count_ = 0;
    std::vector<Rim> rims_;
    TopLoc_Location here_;
    TopoDS_Shell shell_;
};

Result<Shape> NarrowedExtrusion::Run() {
    {
        if (outlineHeight_ <= 0.0 || share_ <= 0.0 || share_ >= 1.0 || inner_.u <= 0.0 || outer_.u <= inner_.u) {
            return Out::Failure("The ends of the solid are not in the right order");
        }
        // Every part of the outline, by its angle around the axis and its distance from it.
        if (const std::string problem = DivideOutline(); !problem.empty()) {
            return Out::Failure(problem);
        }
        if (stretches_.empty() || std::abs(angle_ - stretches_.front().angles.front() - kTurn) > 1.0e-7 ||
            std::abs(stretches_.back().radii.back() - stretches_.front().radii.front()) > 1.0e-7) {
            return Out::Failure("The outline is not closed");
        }

        // All angles count from the start of the outline, where the seams of the two ends lie.
        start_ = stretches_.front().angles.front();
        up_ = gp_Dir(0.0, 0.0, 1.0);
        ahead_ = gp_Dir(std::cos(start_), std::sin(start_), 0.0);
        // Where the line from the origin through the outline meets the large end.
        across_ = Vec2{inner_.u - outer_.u, inner_.v - outer_.v};
        if (std::abs(across_.v) < 1.0e-9 * std::abs(across_.u)) {
            return Out::Failure("The large end must be a cone");
        }
        ends_ = {ConeThrough(inner_, outer_), ConeThrough({share_ * inner_.u, share_ * inner_.v},
                                                          {share_ * outer_.u, share_ * outer_.v})};
        scales_ = {1.0, share_};
        smaller_.SetScale(gp_Pnt(), share_);

        count_ = static_cast<int>(stretches_.size());
        rims_ = std::vector<Rim>(stretches_.size());
        if (const std::string problem = MakeRims(); !problem.empty()) {
            return Out::Failure(problem);
        }

        MakeEdges();

        MakeFaces();
        shell_.Closed(true);
        TopoDS_Solid solid;
        builder_.MakeSolid(solid);
        builder_.Add(solid, shell_);
        // The faces look outwards already, and finding that out again takes as long as building them.
        return BRepCheck_Analyzer(solid, true).IsValid() ? Out::Success(WrapShape(solid))
                                                         : Out::Failure("The sides of the outline cross each other");
    }
}

double NarrowedExtrusion::Onwards(const Vec2& p) {
    const double next = std::atan2(p.v, p.u);
    angle_ = isFirst_ ? next : angle_ + std::remainder(next - angle_, kTurn);
    isFirst_ = false;
    return angle_;
}

std::string NarrowedExtrusion::DivideOutline() {
    for (const auto& curve : outline_) {
        Stretch stretch;
        if (curve.kind == SketchCurveKind::Arc && curve.points.size() == 3 &&
            std::hypot(curve.points[0].u, curve.points[0].v) < 1.0e-9) {
            stretch.isArc = true;
            const double from = Onwards(curve.points[1]);
            const double sweep = std::remainder(std::atan2(curve.points[2].v, curve.points[2].u) - from, kTurn);
            angle_ = from + (sweep > 1.0e-12 ? sweep : sweep + kTurn);
            stretch.angles = {from, angle_};
            stretch.radii.assign(2, std::hypot(curve.points[1].u, curve.points[1].v));
        } else if (curve.kind == SketchCurveKind::Spline && curve.points.size() >= 2) {
            for (const auto& p : curve.points) {
                stretch.angles.push_back(Onwards(p));
                stretch.radii.push_back(std::hypot(p.u, p.v));
            }
        } else {
            return "The outline may only have arcs around the origin and splines";
        }
        if (!stretches_.empty() && (std::abs(stretch.angles.front() - stretches_.back().angles.back()) > 1.0e-7 ||
                                    std::abs(stretch.radii.front() - stretches_.back().radii.back()) > 1.0e-7)) {
            return "The outline is not closed";
        }
        stretches_.push_back(std::move(stretch));
    }
    return {};
}

gp_Ax3 NarrowedExtrusion::Frame(double height) {
    return gp_Ax3(gp_Pnt(0.0, 0.0, height), up_, ahead_);
}

Cone NarrowedExtrusion::ConeThrough(const Vec2& a, const Vec2& b) {
    const double slope = std::atan((b.u - a.u) / (b.v - a.v));
    return Cone{new Geom_ConicalSurface(Frame(a.v), slope, a.u), a.v, slope};
}

Vec2 NarrowedExtrusion::OnEnd(double radius) {
    const double scale =
        (outer_.u * across_.v - outer_.v * across_.u) / (radius * across_.v - outlineHeight_ * across_.u);
    return {radius * scale, outlineHeight_ * scale};
}

gp_Pnt NarrowedExtrusion::InSpace(const Vec2& p, double turned) {
    return gp_Pnt(p.u * std::cos(start_ + turned), p.u * std::sin(start_ + turned), p.v);
}

Geom2d_Line* NarrowedExtrusion::FlatLine(double v) {
    return new Geom2d_Line(gp_Pnt2d(0.0, v), gp_Dir2d(1.0, 0.0));
}

std::string NarrowedExtrusion::MakeRims() {
    for (int i = 0; i < count_; ++i) {
        const Stretch& stretch = stretches_[i];
        Rim& rim = rims_[i];
        const Vec2 first = OnEnd(stretch.radii.front());
        if (first.v <= 0.0 || first.u <= inner_.u) {
            return "The outline does not lie on the large end";
        }
        rim.from = stretch.angles.front() - start_;
        rim.to = stretch.angles.back() - start_;
        rim.reach = std::hypot(first.u, first.v);
        builder_.MakeVertex(rim.corners[0], InSpace(first, rim.from), kJoin);
        builder_.MakeVertex(rim.corners[1], InSpace({share_ * first.u, share_ * first.v}, rim.from), kJoin);
        if (stretch.isArc) {
            const Cone side = ConeThrough({share_ * first.u, share_ * first.v}, first);
            rim.side = side.surface;
            for (int end = 0; end < 2; ++end) {
                const double height = scales_[end] * first.v;
                rim.curves[end] = new Geom_Circle(Frame(height).Ax2(), scales_[end] * first.u);
                rim.onEnd[end] = FlatLine(ends_[end].Along(height));
                rim.onSide[end] = FlatLine(side.Along(height));
            }
            continue;
        }
        // A spline on the cone of the large end, and from it the same curve in space.
        const int points = static_cast<int>(stretch.angles.size());
        const Handle(NCollection_HArray1<gp_Pnt2d>) through = new NCollection_HArray1<gp_Pnt2d>(1, points);
        const Handle(NCollection_HArray1<double>) lengths = new NCollection_HArray1<double>(1, points);
        gp_Pnt before;
        for (int k = 0; k < points; ++k) {
            const Vec2 p = OnEnd(stretch.radii[k]);
            const gp_Pnt here = InSpace(p, stretch.angles[k] - start_);
            lengths->SetValue(k + 1, k == 0 ? 0.0 : lengths->Value(k) + before.Distance(here));
            through->SetValue(k + 1, gp_Pnt2d(stretch.angles[k] - start_, ends_[0].Along(p.v)));
            before = here;
        }
        Geom2dAPI_Interpolate interpolate(through, lengths, false, 1.0e-12);
        interpolate.Perform();
        if (!interpolate.IsDone()) {
            return "The outline has points that lie on each other";
        }
        const Handle(Geom2d_BSplineCurve) flat = interpolate.Curve();
        rim.from = flat->FirstParameter();
        rim.to = flat->LastParameter();
        Adaptor3d_CurveOnSurface lifted(new Geom2dAdaptor_Curve(flat), new GeomAdaptor_Surface(ends_[0].surface));
        Handle(Geom_Curve) curve;
        double worst = 0.0;
        double average = 0.0;
        GeomLib::BuildCurve3d(kLift, lifted, rim.from, rim.to, curve, worst, average, GeomAbs_C2);
        const Handle(Geom_BSplineCurve) lift = Handle(Geom_BSplineCurve)::DownCast(curve);
        if (lift.IsNull() || lift->IsRational()) {
            return "The outline could not be put onto the large end";
        }
        rim.tolerance = std::max(kJoin, 2.0 * worst);
        const Handle(Geom2d_BSplineCurve) flatSmall = Handle(Geom2d_BSplineCurve)::DownCast(flat->Copy());
        for (int k = 1; k <= flatSmall->NbPoles(); ++k) {
            flatSmall->SetPole(k, gp_Pnt2d(flat->Pole(k).X(), share_ * flat->Pole(k).Y()));
        }
        rim.curves[0] = lift;
        rim.curves[1] = Handle(Geom_Curve)::DownCast(lift->Transformed(smaller_));
        rim.onEnd[0] = flat;
        rim.onEnd[1] = flatSmall;
        // The side is straight from the small end, where its second parameter is `share`, to the large one.
        NCollection_Array2<gp_Pnt> poles(1, lift->NbPoles(), 1, 2);
        for (int k = 1; k <= lift->NbPoles(); ++k) {
            poles.SetValue(k, 1, lift->Pole(k).Transformed(smaller_));
            poles.SetValue(k, 2, lift->Pole(k));
        }
        NCollection_Array1<double> span(1, 2);
        span.SetValue(1, share_);
        span.SetValue(2, 1.0);
        NCollection_Array1<int> twice(1, 2);
        twice.Init(2);
        rim.side =
            new Geom_BSplineSurface(poles, lift->Knots(), span, lift->Multiplicities(), twice, lift->Degree(), 1);
        rim.onSide[0] = FlatLine(1.0);
        rim.onSide[1] = FlatLine(share_);
    }
    return {};
}

Handle(Geom2d_Curve) NarrowedExtrusion::UpSide(const Rim& rim, const Rim& corner, double place) {
    if (!Handle(Geom_ConicalSurface)::DownCast(rim.side).IsNull()) {
        return new Geom2d_Line(gp_Pnt2d(place, -share_ * corner.reach), gp_Dir2d(0.0, 1.0));
    }
    NCollection_Array1<gp_Pnt2d> poles(1, 2);
    poles.SetValue(1, gp_Pnt2d(place, share_));
    poles.SetValue(2, gp_Pnt2d(place, 1.0));
    NCollection_Array1<double> knots(1, 2);
    knots.SetValue(1, share_ * corner.reach);
    knots.SetValue(2, corner.reach);
    NCollection_Array1<int> twice(1, 2);
    twice.Init(2);
    return new Geom2d_BSplineCurve(poles, knots, twice, 1);
}

TopoDS_Edge NarrowedExtrusion::EdgeBetween(const Handle(Geom_Curve) & curve, const TopoDS_Vertex& from, const TopoDS_Vertex& to, double tolerance) {
    TopoDS_Edge edge;
    builder_.MakeEdge(edge, curve, tolerance);
    builder_.Add(edge, from.Oriented(TopAbs_FORWARD));
    builder_.Add(edge, to.Oriented(TopAbs_REVERSED));
    return edge;
}

void NarrowedExtrusion::MakeEdges() {
    for (int i = 0; i < count_; ++i) {
        Rim& rim = rims_[i];
        const Rim& last = rims_[(i + count_ - 1) % count_];
        const Rim& next = rims_[(i + 1) % count_];
        const gp_Pnt corner = BRep_Tool::Pnt(rim.corners[0]);
        rim.up = EdgeBetween(new Geom_Line(gp_Pnt(), gp_Dir(corner.XYZ())), rim.corners[1], rim.corners[0], kJoin);
        builder_.UpdateEdge(rim.up, UpSide(rim, rim, rim.from), rim.side, here_, kJoin);
        builder_.UpdateEdge(rim.up, UpSide(last, rim, last.to), last.side, here_, kJoin);
        builder_.Range(rim.up, share_ * rim.reach, rim.reach);
        for (int end = 0; end < 2; ++end) {
            rim.edges[end] = EdgeBetween(rim.curves[end], rim.corners[end], next.corners[end], rim.tolerance);
            builder_.UpdateEdge(rim.edges[end], rim.onEnd[end], ends_[end].surface, here_, rim.tolerance);
            builder_.UpdateEdge(rim.edges[end], rim.onSide[end], rim.side, here_, rim.tolerance);
            builder_.Range(rim.edges[end], rim.from, rim.to);
        }
    }
}

void NarrowedExtrusion::MakeFaces() {
    builder_.MakeShell(shell_);
    const auto addFace = [&](const Handle(Geom_Surface) & surface, const TopoDS_Wire& wire, bool outwards) {
        TopoDS_Face face;
        builder_.MakeFace(face, surface, kJoin);
        builder_.Add(face, wire);
        builder_.Add(shell_, outwards ? face : TopoDS::Face(face.Reversed()));
    };
    for (int i = 0; i < count_; ++i) {
        const Rim& rim = rims_[i];
        TopoDS_Wire wire;
        builder_.MakeWire(wire);
        builder_.Add(wire, rim.edges[1]);
        builder_.Add(wire, rims_[(i + 1) % count_].up);
        builder_.Add(wire, rim.edges[0].Reversed());
        builder_.Add(wire, rim.up.Reversed());
        wire.Closed(true);
        addFace(rim.side, wire, true);
    }
    // Each end is a cone from the outline to a circle, and flat inside that.
    for (int end = 0; end < 2; ++end) {
        const Cone& cone = ends_[end];
        const Vec2 edge{scales_[end] * inner_.u, scales_[end] * inner_.v};
        const gp_Pnt first = BRep_Tool::Pnt(rims_.front().corners[end]);
        const double rise = cone.Along(first.Z());
        TopoDS_Vertex corner;
        builder_.MakeVertex(corner, InSpace(edge, 0.0), kJoin);
        const Handle(Geom_Plane) flat = new Geom_Plane(Frame(edge.v));
        TopoDS_Edge circle = EdgeBetween(new Geom_Circle(Frame(edge.v).Ax2(), edge.u), corner, corner, kJoin);
        builder_.UpdateEdge(circle, FlatLine(0.0), cone.surface, here_, kJoin);
        builder_.UpdateEdge(circle, new Geom2d_Circle(gp_Ax22d(), edge.u), flat, here_, kJoin);
        builder_.Range(circle, 0.0, kTurn);
        const gp_Pnt at = BRep_Tool::Pnt(corner);
        TopoDS_Edge seam = EdgeBetween(new Geom_Line(at, gp_Dir(first.XYZ() - at.XYZ())), corner,
                                       rims_.front().corners[end], kJoin);
        const gp_Dir2d along(0.0, rise > 0.0 ? 1.0 : -1.0);
        const Handle(Geom2d_Curve) low = new Geom2d_Line(gp_Pnt2d(0.0, 0.0), along);
        const Handle(Geom2d_Curve) high = new Geom2d_Line(gp_Pnt2d(kTurn, 0.0), along);
        // Around the face the seam runs to the outline at one of its two places, and back at the other.
        builder_.UpdateEdge(seam, rise > 0.0 ? high : low, rise > 0.0 ? low : high, cone.surface, here_, kJoin);
        builder_.Range(seam, 0.0, std::abs(rise));
        TopoDS_Wire wire;
        builder_.MakeWire(wire);
        for (const auto& rim : rims_) {
            builder_.Add(wire, rim.edges[end].Oriented(rise > 0.0 ? TopAbs_REVERSED : TopAbs_FORWARD));
        }
        builder_.Add(wire, seam);
        builder_.Add(wire, circle.Oriented(rise > 0.0 ? TopAbs_FORWARD : TopAbs_REVERSED));
        builder_.Add(wire, seam.Reversed());
        wire.Closed(true);
        // Both faces look away from the origin at the large end, and towards it at the small one.
        const bool isLarge = end == 0;
        const bool coneLooksAway = edge.u * std::cos(cone.slope) > edge.v * std::sin(cone.slope);
        addFace(cone.surface, wire, coneLooksAway == isLarge);
        TopoDS_Wire around;
        builder_.MakeWire(around);
        builder_.Add(around, circle);
        around.Closed(true);
        addFace(flat, around, (edge.v > 0.0) == isLarge);
    }
}

} // namespace

Result<Shape> ExtrudeTowardsOrigin(const std::vector<ProfileCurve>& outline, double outlineHeight, const Vec2& outer,
                                   const Vec2& inner, double share) {
    return Guarded("The outline could not be narrowed", [&]() { return NarrowedExtrusion(outline, outlineHeight, outer, inner, share).Run(); });
}

Result<Shape> MakeRoundWire(const std::vector<Vec3>& points, double diameter) {
    return Guarded("The wire could not be built", [&]() -> Out {
        if (points.size() < 2 || diameter <= 0.0) {
            return Out::Failure("A wire needs two points and a diameter");
        }
        const Handle(NCollection_HArray1<gp_Pnt>) through =
            new NCollection_HArray1<gp_Pnt>(1, static_cast<int>(points.size()));
        for (std::size_t i = 0; i < points.size(); ++i) {
            through->SetValue(static_cast<int>(i) + 1, ToPoint(points[i]));
        }
        GeomAPI_Interpolate curve(through, false, 1.0e-7);
        curve.Perform();
        if (!curve.IsDone()) {
            return Out::Failure("The wire could not be built");
        }
        const Handle(Geom_BSplineCurve) path = curve.Curve();
        gp_Pnt start;
        gp_Vec along;
        path->D1(path->FirstParameter(), start, along);
        const TopoDS_Wire spine = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(path).Edge()).Wire();
        const TopoDS_Wire circle =
            BRepBuilderAPI_MakeWire(
                BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(start, gp_Dir(along)), 0.5 * diameter)).Edge())
                .Wire();
        BRepOffsetAPI_MakePipeShell pipe(spine);
        pipe.SetDiscreteMode(); // The curve may be straight in places.
        pipe.Add(circle, false, false);
        pipe.Build();
        if (!pipe.IsDone() || !pipe.MakeSolid()) {
            return Out::Failure("The wire bends too tightly for its diameter");
        }
        return Checked(pipe.Shape());
    });
}

Result<Shape> MakeClosedBand(const std::vector<std::vector<Vec3>>& loops) {
    return Guarded("The band could not be built", [&]() -> Out {
        if (loops.size() < 3 || loops.front().size() < 4) {
            return Out::Failure("A band needs three loops with four points each");
        }
        std::vector<TopoDS_Edge> edges;
        for (const auto& loop : loops) {
            if (loop.size() != loops.front().size()) {
                return Out::Failure("The loops of a band need the same number of points");
            }
            const Handle(NCollection_HArray1<gp_Pnt>) through = new NCollection_HArray1<gp_Pnt>(1, static_cast<int>(loop.size()));
            const Handle(NCollection_HArray1<double>) steps = new NCollection_HArray1<double>(1, static_cast<int>(loop.size()) + 1);
            for (std::size_t i = 0; i < loop.size(); ++i) {
                through->SetValue(static_cast<int>(i) + 1, ToPoint(loop[i]));
                steps->SetValue(static_cast<int>(i) + 1, static_cast<double>(i)); // So that the lines between two loops join equal places.
            }
            steps->SetValue(static_cast<int>(loop.size()) + 1, static_cast<double>(loop.size()));
            GeomAPI_Interpolate curve(through, steps, true, 1.0e-7);
            curve.Perform();
            if (!curve.IsDone()) {
                return Out::Failure("The band could not be built");
            }
            edges.push_back(BRepBuilderAPI_MakeEdge(curve.Curve()).Edge());
        }
        BRepBuilderAPI_Sewing sewing(1.0e-5);
        for (std::size_t i = 0; i < edges.size(); ++i) {
            sewing.Add(BRepFill::Face(edges[i], edges[(i + 1) % edges.size()]));
        }
        sewing.Perform();
        const TopExp_Explorer shell(sewing.SewedShape(), TopAbs_SHELL);
        if (!shell.More() || !BRep_Tool::IsClosed(shell.Current())) {
            return Out::Failure("The band does not close");
        }
        TopoDS_Solid solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(shell.Current())).Solid();
        BRepLib::OrientClosedSolid(solid);
        return Checked(solid);
    });
}

Result<Shape> TurnOutline(const std::vector<ProfileCurve>& outline) {
    return Guarded("The outline could not be turned", [&]() -> Out {
        const TopoDS_Wire wire = WireOf(outline, kUprightPlane);
        if (wire.IsNull()) {
            return Out::Failure("The outline is not closed");
        }
        const TopoDS_Face face = BRepBuilderAPI_MakeFace(wire, true).Face();
        return Checked(BRepPrimAPI_MakeRevol(face, gp_Ax1(gp_Pnt(), gp_Dir(0.0, 0.0, 1.0)), true).Shape());
    });
}

Result<Shape> TurnPolygon(const std::vector<Vec2>& corners) {
    std::vector<ProfileCurve> outline;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        outline.push_back({SketchCurveKind::Line, {corners[i], corners[(i + 1) % corners.size()]}, 0.0});
    }
    return TurnOutline(outline);
}

} // namespace spark3d::kernel
