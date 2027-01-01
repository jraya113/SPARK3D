#include "spark3d/kernel/bend_part.hpp"

#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BOPTools_AlgoTools.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepTools.hxx>
#include <BRepTools_History.hxx>
#include <BRepTools_Modification.hxx>
#include <BRepTools_Modifier.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <GeomAPI.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Circle.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Line.hxx>
#include <Geom_Plane.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_Array2.hxx>
#include <NCollection_DataMap.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <NCollection_Map.hxx>
#include <ShapeFix_ShapeTolerance.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;
using ShapeList = NCollection_List<TopoDS_Shape>;
constexpr double kFit = 2.0e-7;   // How close a fitted curve or surface stays to the true one
constexpr double kLoose = 1.0e-6; // The tolerance of what touches a fitted curve or surface
constexpr double kExact = 1.0e-9; // Directions closer than this angle count as the same
constexpr int kMostSpans = 256;

/// The bend in its own frame: x runs across the bend line into the bent side, y along the line and z to
/// the axis of the bend, which lies at x = start and z = radius. The zone is `length` wide.
struct Bend {
    gp_Trsf toLocal;
    gp_Trsf toWorld;
    double start = 0.0;
    double radius = 0.0;
    double length = 0.0;

    /// Moves a point of the zone to where the bend puts it, and directions at that point with it. `twist`
    /// is how `one` changes along `other`, as on a surface with these two directions.
    void Map(gp_Pnt& point, gp_Vec* one = nullptr, gp_Vec* other = nullptr, gp_Vec* twist = nullptr) const {
        const gp_Pnt p = point.Transformed(toLocal);
        const double s = std::sin((p.X() - start) / radius);
        const double c = std::cos((p.X() - start) / radius);
        const double grow = (radius - p.Z()) / radius;
        const auto turned = [&](const gp_Vec& v) {
            return gp_Vec(v.X() * grow * c - v.Z() * s, v.Y(), v.X() * grow * s + v.Z() * c);
        };
        if (twist != nullptr) {
            const gp_Vec v = one->Transformed(toLocal);
            const gp_Vec w = other->Transformed(toLocal);
            const double xx = v.X() * w.X() * grow / radius;
            const double xz = (v.X() * w.Z() + v.Z() * w.X()) / radius;
            const gp_Vec bent = turned(twist->Transformed(toLocal)) + gp_Vec(-xx * s - xz * c, 0.0, xx * c - xz * s);
            *twist = bent.Transformed(toWorld);
        }
        for (gp_Vec* v : {one, other}) {
            if (v != nullptr) {
                *v = turned(v->Transformed(toLocal)).Transformed(toWorld);
            }
        }
        point = gp_Pnt(start + grow * radius * s, p.Y(), radius - grow * radius * c).Transformed(toWorld);
    }

    /// The bend moves all of a plane x = const in one piece: to the start of the zone, and about the axis.
    /// Behind the zone, everything moves like the plane at its end.
    [[nodiscard]] gp_Trsf Turn(double x) const {
        gp_Trsf slide;
        slide.SetTranslation(gp_Vec(start - x, 0.0, 0.0).Transformed(toWorld));
        gp_Trsf turn;
        const gp_Ax1 axis(gp_Pnt(start, 0.0, radius), gp_Dir(0.0, -1.0, 0.0));
        turn.SetRotation(axis.Transformed(toWorld), (x - start) / radius);
        return turn * slide;
    }
};

/// The knots of a cubic curve with equal spans that only has to be smooth where they meet.
struct Knots {
    NCollection_Array1<double> at;
    NCollection_Array1<int> counts;

    Knots(int spans, double from, double to) : at(1, spans + 1), counts(1, spans + 1) {
        for (int i = 0; i <= spans; ++i) {
            at.SetValue(i + 1, i == spans ? to : from + (to - from) * i / spans);
            counts.SetValue(i + 1, i == 0 || i == spans ? 4 : 2);
        }
    }
};

/// A cubic curve that has the points and directions of `at`, with as many spans as it takes to stay
/// within kFit of it. It keeps the parameter. `worst` grows to the distance that is left.
template <typename Spline, typename Point, typename Vector, typename At>
Handle(Spline) FitCurve(double from, double to, const At& at, double& worst) {
    for (int spans = 1;; spans *= 2) {
        const Knots knots(spans, from, to);
        const double step = (to - from) / spans;
        NCollection_Array1<Point> poles(1, 2 * spans + 2);
        Point p;
        Vector d;
        for (int i = 0; i <= spans; ++i) {
            at(knots.at(i + 1), p, d);
            poles.SetValue(2 * i + 1, i == 0 ? p : p.Translated(d * (-step / 3.0)));
            poles.SetValue(2 * i + 2, i == spans ? p : p.Translated(d * (step / 3.0)));
        }
        Handle(Spline) curve = new Spline(poles, knots.at, knots.counts, 3);
        double error = 0.0;
        for (int i = 0; i < 4 * spans; ++i) {
            if (i % 4 != 0) {
                at(from + step * i / 4.0, p, d);
                error = std::max(error, curve->Value(from + step * i / 4.0).Distance(p));
            }
        }
        if (error <= kFit || spans >= kMostSpans) {
            worst = std::max(worst, error);
            return curve;
        }
    }
}

/// The same for a surface. `at` gives the point, both directions and how one changes along the other.
template <typename At>
Handle(Geom_BSplineSurface) FitSurface(double u1, double u2, double v1, double v2, const At& at, double& worst) {
    for (int nu = 1, nv = 1;;) {
        const Knots u(nu, u1, u2);
        const Knots v(nv, v1, v2);
        const double du = (u2 - u1) / nu;
        const double dv = (v2 - v1) / nv;
        NCollection_Array2<gp_Pnt> poles(1, 2 * nu + 2, 1, 2 * nv + 2);
        gp_Pnt p;
        gp_Vec a;
        gp_Vec b;
        gp_Vec twist;
        for (int i = 0; i <= nu; ++i) {
            for (int j = 0; j <= nv; ++j) {
                at(u.at(i + 1), v.at(j + 1), p, a, b, twist);
                for (int k = 0; k < 4; ++k) {
                    const double ou = k % 2 == 0 ? (i == 0 ? 0.0 : -du / 3.0) : (i == nu ? 0.0 : du / 3.0);
                    const double ov = k / 2 == 0 ? (j == 0 ? 0.0 : -dv / 3.0) : (j == nv ? 0.0 : dv / 3.0);
                    poles.SetValue(2 * i + 1 + k % 2, 2 * j + 1 + k / 2, p.Translated(a * ou + b * ov + twist * (ou * ov)));
                }
            }
        }
        Handle(Geom_BSplineSurface) surface = new Geom_BSplineSurface(poles, u.at, v.at, u.counts, v.counts, 3, 3);

        // The distance that is left half way between the knots: along u, along v, and across a patch.
        double left[3] = {0.0, 0.0, 0.0};
        for (int i = 0; i <= 2 * nu; ++i) {
            for (int j = i % 2 == 0 ? 1 : 0; j <= 2 * nv; j += i % 2 == 0 ? 2 : 1) {
                at(u1 + du * i / 2.0, v1 + dv * j / 2.0, p, a, b, twist);
                double& error = left[j % 2 == 0 ? 0 : (i % 2 == 0 ? 1 : 2)];
                error = std::max(error, surface->Value(u1 + du * i / 2.0, v1 + dv * j / 2.0).Distance(p));
            }
        }
        const bool finerU = nu < kMostSpans && (left[0] > 0.5 * kFit || (left[2] > kFit && left[1] <= 0.5 * kFit));
        const bool finerV = nv < kMostSpans && (left[1] > 0.5 * kFit || (left[2] > kFit && left[0] <= 0.5 * kFit));
        const double error = std::max({left[0], left[1], left[2]});
        if (error <= kFit || (!finerU && !finerV)) {
            worst = std::max(worst, error);
            return surface;
        }
        nu *= finerU ? 2 : 1;
        nv *= finerV ? 2 : 1;
    }
}

/// The part of the body that a piece belongs to. A shape between two parts counts for the first of them.
enum class Part { Before, Behind, Zone };

/// A face after the bend. A null surface means that it stays as it is.
struct NewFace {
    Handle(Geom_Surface) surface;
    bool isFlat = false; // The same plane, with other lines in it
    gp_Pln plane;
    // Otherwise the new surface has the point of u, v at uTo and vTo.
    bool isSame = true;
    double uTo[3] = {0.0, 1.0, 0.0};
    double vTo[3] = {0.0, 0.0, 1.0};
};

/// An edge after the bend. A null curve means that it stays as it is.
struct NewEdge {
    Handle(Geom_Curve) curve;
    // The old parameter is scale times the new one plus shift.
    double scale = 1.0;
    double shift = 0.0;
};

/// Gives every face, edge and corner of the divided body its place after the bend. They keep their
/// neighbours, and the faces keep their parameters where they can, so that the edges still fit on them.
class Bender : public BRepTools_Modification {
public:
    explicit Bender(const Bend& bend) : bend_(bend), behind_(bend.Turn(bend.start + bend.length)) {}

    /// Says which part a solid of the divided body is.
    void Assign(const TopoDS_Shape& solid, Part part) {
        for (const TopAbs_ShapeEnum type : {TopAbs_FACE, TopAbs_EDGE, TopAbs_VERTEX}) {
            for (TopExp_Explorer it(solid, type); it.More(); it.Next()) {
                if (Part* known = parts_.ChangeSeek(it.Current())) {
                    *known = std::min(*known, part);
                } else {
                    parts_.Bind(it.Current(), part);
                }
            }
        }
    }

    [[nodiscard]] double Worst() const { return worst_; }
    /// The old faces and edges that got a fitted surface or curve.
    [[nodiscard]] const ShapeList& Fitted() const { return fitted_; }

    // The new surfaces and curves are where they belong, so they need no place of their own.
    bool NewSurface(const TopoDS_Face& face, Handle(Geom_Surface)& surface, TopLoc_Location&, double& tolerance,
                    bool& reverseWires, bool& reverseFace) override {
        surface = Of(face).surface;
        tolerance = BRep_Tool::Tolerance(face);
        reverseWires = false;
        reverseFace = false;
        return !surface.IsNull();
    }

    bool NewCurve(const TopoDS_Edge& edge, Handle(Geom_Curve)& curve, TopLoc_Location&, double& tolerance) override {
        curve = Of(edge).curve;
        tolerance = BRep_Tool::Tolerance(edge);
        return !curve.IsNull();
    }

    bool NewPoint(const TopoDS_Vertex& vertex, gp_Pnt& point, double& tolerance) override {
        const Part part = PartOf(vertex);
        point = BRep_Tool::Pnt(vertex);
        tolerance = BRep_Tool::Tolerance(vertex);
        if (part == Part::Behind) {
            point.Transform(behind_);
        } else if (part == Part::Zone) {
            bend_.Map(point);
        }
        return part != Part::Before;
    }

    bool NewCurve2d(const TopoDS_Edge& edge, const TopoDS_Face& face, const TopoDS_Edge&, const TopoDS_Face&,
                    Handle(Geom2d_Curve)& line, double& tolerance) override {
        const NewFace onto = Of(face);
        double from = 0.0;
        double to = 0.0;
        const Handle(Geom2d_Curve) old = BRep_Tool::CurveOnSurface(edge, face, from, to);
        if (onto.surface.IsNull() || old.IsNull()) {
            return false;
        }
        const NewEdge moved = Of(edge);
        tolerance = BRep_Tool::Tolerance(edge);
        if (onto.isFlat) {
            const Handle(Geom_Curve) inSpace = moved.curve.IsNull() ? BRep_Tool::Curve(edge, from, to) : moved.curve;
            line = inSpace.IsNull() ? Handle(Geom2d_Curve)() : GeomAPI::To2d(inSpace, onto.plane);
        } else if (onto.isSame && moved.scale == 1.0 && moved.shift == 0.0) {
            line = old;
        } else {
            const auto mapped = [&](double t, gp_Pnt2d& p, gp_Vec2d& d) {
                old->D1(moved.scale * t + moved.shift, p, d);
                p.SetCoord(onto.uTo[0] + onto.uTo[1] * p.X() + onto.uTo[2] * p.Y(),
                           onto.vTo[0] + onto.vTo[1] * p.X() + onto.vTo[2] * p.Y());
                d.SetCoord(moved.scale * (onto.uTo[1] * d.X() + onto.uTo[2] * d.Y()),
                           moved.scale * (onto.vTo[1] * d.X() + onto.vTo[2] * d.Y()));
            };
            line = FitCurve<Geom2d_BSplineCurve, gp_Pnt2d, gp_Vec2d>(
                (from - moved.shift) / moved.scale, (to - moved.shift) / moved.scale, mapped, worst_);
        }
        return !line.IsNull();
    }

    bool NewParameter(const TopoDS_Vertex& vertex, const TopoDS_Edge& edge, double& parameter, double& tolerance) override {
        const NewEdge moved = Of(edge);
        parameter = (BRep_Tool::Parameter(vertex, edge) - moved.shift) / moved.scale;
        tolerance = BRep_Tool::Tolerance(vertex);
        return moved.scale != 1.0 || moved.shift != 0.0;
    }

    // The bend is smooth, so faces that met smoothly still do.
    GeomAbs_Shape Continuity(const TopoDS_Edge& edge, const TopoDS_Face& one, const TopoDS_Face& other,
                             const TopoDS_Edge&, const TopoDS_Face&, const TopoDS_Face&) override {
        return BRep_Tool::Continuity(edge, one, other);
    }

private:
    [[nodiscard]] Part PartOf(const TopoDS_Shape& shape) const {
        const Part* known = parts_.Seek(shape);
        return known != nullptr ? *known : Part::Before;
    }

    [[nodiscard]] NewFace Of(const TopoDS_Face& face) {
        if (const NewFace* known = faces_.Seek(face)) {
            return *known;
        }
        NewFace made;
        const Handle(Geom_Surface) old = BRep_Tool::Surface(face);
        if (PartOf(face) == Part::Behind) {
            made.surface = Handle(Geom_Surface)::DownCast(old->Transformed(behind_));
        } else if (PartOf(face) == Part::Zone) {
            Bent(face, old, made);
        }
        faces_.Bind(face, made);
        return made;
    }

    void Bent(const TopoDS_Face& face, const Handle(Geom_Surface)& old, NewFace& made) {
        Handle(Geom_Surface) base = old;
        if (const auto trimmed = Handle(Geom_RectangularTrimmedSurface)::DownCast(base)) {
            base = trimmed->BasisSurface();
        }
        if (const auto plane = Handle(Geom_Plane)::DownCast(base)) {
            const gp_Ax3& frame = plane->Position();
            const gp_Pnt origin = frame.Location().Transformed(bend_.toLocal);
            const gp_Vec x = gp_Vec(frame.XDirection()).Transformed(bend_.toLocal);
            const gp_Vec y = gp_Vec(frame.YDirection()).Transformed(bend_.toLocal);
            const gp_Dir normal(x.Crossed(y));
            if (normal.IsParallel(gp::DX(), kExact)) {
                made.surface = Handle(Geom_Surface)::DownCast(base->Transformed(bend_.Turn(origin.X())));
                return;
            }
            if (normal.IsParallel(gp::DY(), kExact)) {
                made.surface = base;
                made.isFlat = true;
                made.plane = plane->Pln();
                return;
            }
            if (normal.IsParallel(gp::DZ(), kExact)) {
                // A cylinder about the axis of the bend. It turns the way that keeps the outside outside.
                const double side = normal.Z() > 0.0 ? 1.0 : -1.0;
                gp_Ax3 around(gp_Pnt(bend_.start, 0.0, bend_.radius), gp_Dir(0.0, side, 0.0), gp_Dir(0.0, 0.0, -1.0));
                if (side > 0.0) {
                    around.YReverse();
                }
                made.surface = new Geom_CylindricalSurface(around.Transformed(bend_.toWorld), bend_.radius - origin.Z());
                made.isSame = false;
                const double uTo[3] = {origin.X() - bend_.start, x.X(), y.X()};
                const double vTo[3] = {origin.Y(), x.Y(), y.Y()};
                for (int i = 0; i < 3; ++i) {
                    made.uTo[i] = uTo[i] / bend_.radius;
                    made.vTo[i] = side * vTo[i];
                }
                return;
            }
        }
        // Any other surface: fitted over the part that the face uses, and a little more where there is more.
        double low[2];
        double high[2];
        double least[2];
        double most[2];
        BRepTools::UVBounds(face, low[0], high[0], low[1], high[1]);
        old->Bounds(least[0], most[0], least[1], most[1]);
        for (const int i : {0, 1}) {
            const double more = 0.02 * (high[i] - low[i]);
            if (i == 0 ? old->IsUPeriodic() : old->IsVPeriodic()) {
                const double room = std::max(0.0, 0.5 * (most[i] - least[i] - (high[i] - low[i])));
                least[i] = low[i] - room;
                most[i] = high[i] + room;
            }
            low[i] = std::max(least[i], low[i] - more);
            high[i] = std::min(most[i], high[i] + more);
        }
        const auto bent = [&](double u, double v, gp_Pnt& p, gp_Vec& a, gp_Vec& b, gp_Vec& twist) {
            gp_Vec aa;
            gp_Vec bb;
            old->D2(u, v, p, a, b, aa, bb, twist);
            bend_.Map(p, &a, &b, &twist);
        };
        made.surface = FitSurface(low[0], high[0], low[1], high[1], bent, worst_);
        fitted_.Append(face);
    }

    [[nodiscard]] NewEdge Of(const TopoDS_Edge& edge) {
        if (const NewEdge* known = edges_.Seek(edge)) {
            return *known;
        }
        NewEdge made;
        double from = 0.0;
        double to = 0.0;
        const Handle(Geom_Curve) old = BRep_Tool::Curve(edge, from, to);
        if (!old.IsNull() && PartOf(edge) == Part::Behind) {
            made.curve = Handle(Geom_Curve)::DownCast(old->Transformed(behind_));
        } else if (!old.IsNull() && PartOf(edge) == Part::Zone) {
            Bent(edge, old, from, to, made);
        }
        edges_.Bind(edge, made);
        return made;
    }

    void Bent(const TopoDS_Edge& edge, const Handle(Geom_Curve)& old, double from, double to, NewEdge& made) {
        Handle(Geom_Curve) base = old;
        if (const auto trimmed = Handle(Geom_TrimmedCurve)::DownCast(base)) {
            base = trimmed->BasisCurve();
        }
        if (const auto line = Handle(Geom_Line)::DownCast(base)) {
            const gp_Pnt origin = line->Position().Location().Transformed(bend_.toLocal);
            const gp_Dir along = line->Position().Direction().Transformed(bend_.toLocal);
            if (along.IsParallel(gp::DX(), kExact)) {
                // Across the bend line: an arc about the axis, as long as the line was in the neutral plane.
                const double way = along.X() > 0.0 ? 1.0 : -1.0;
                const gp_Ax2 around(gp_Pnt(bend_.start, origin.Y(), bend_.radius), gp_Dir(0.0, -way, 0.0),
                                    gp_Dir(0.0, 0.0, -1.0));
                made.curve = new Geom_Circle(around.Transformed(bend_.toWorld), bend_.radius - origin.Z());
                made.scale = bend_.radius;
                made.shift = -way * (origin.X() - bend_.start);
                return;
            }
            if (along.IsNormal(gp::DX(), kExact)) {
                made.curve = Handle(Geom_Curve)::DownCast(base->Transformed(bend_.Turn(origin.X())));
                return;
            }
        }
        const auto bent = [&](double t, gp_Pnt& p, gp_Vec& d) {
            old->D1(t, p, d);
            bend_.Map(p, &d);
        };
        made.curve = FitCurve<Geom_BSplineCurve, gp_Pnt, gp_Vec>(from, to, bent, worst_);
        fitted_.Append(edge);
    }

    Bend bend_;
    gp_Trsf behind_;
    NCollection_DataMap<TopoDS_Shape, Part, TopTools_ShapeMapHasher> parts_;
    NCollection_DataMap<TopoDS_Shape, NewFace, TopTools_ShapeMapHasher> faces_;
    NCollection_DataMap<TopoDS_Shape, NewEdge, TopTools_ShapeMapHasher> edges_;
    ShapeList fitted_;
    double worst_ = 0.0;
};

/// What a face or an edge of the body is after some steps. Nothing when it is gone.
ShapeList NowOf(const BRepTools_History& steps, const TopoDS_Shape& shape) {
    ShapeList now = steps.Modified(shape);
    if (now.IsEmpty() && !steps.IsRemoved(shape)) {
        now.Append(shape);
    }
    return now;
}

/// A solid of the divided body.
struct Piece {
    TopoDS_Shape solid;
    Part part = Part::Before;
    bool isLate = false; // In the second half of a full turn, or behind it
    Bnd_Box box;
};

/// One solid from the outer faces of solids that share their inner faces.
TopoDS_Shape Joined(const ShapeList& solids) {
    NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> owners;
    for (const TopoDS_Shape& solid : solids) {
        TopExp::MapShapesAndAncestors(solid, TopAbs_FACE, TopAbs_SOLID, owners);
    }
    BRep_Builder builder;
    TopoDS_Compound skin;
    builder.MakeCompound(skin);
    for (int i = 1; i <= owners.Extent(); ++i) {
        if (owners(i).Extent() == 1) {
            builder.Add(skin, owners.FindKey(i));
        }
    }
    ShapeList blocks;
    BOPTools_AlgoTools::MakeConnexityBlocks(skin, TopAbs_EDGE, TopAbs_FACE, blocks);
    TopoDS_Solid joined;
    builder.MakeSolid(joined);
    for (const TopoDS_Shape& block : blocks) {
        TopoDS_Shell shell;
        builder.MakeShell(shell);
        for (TopExp_Explorer it(block, TopAbs_FACE); it.More(); it.Next()) {
            builder.Add(shell, it.Current());
        }
        shell.Closed(BRep_Tool::IsClosed(shell));
        builder.Add(joined, shell);
    }
    return joined;
}

/// Merges the faces that the division split without need. The edges that `body` had before stay.
TopoDS_Shape Tidied(const TopoDS_Shape& shape, const TopoDS_Shape& body, BRepTools_History& steps) {
    try {
        NCollection_Map<TopoDS_Shape, TopTools_ShapeMapHasher> kept;
        for (TopExp_Explorer it(body, TopAbs_EDGE); it.More(); it.Next()) {
            for (const TopoDS_Shape& edge : NowOf(steps, it.Current())) {
                kept.Add(edge);
            }
        }
        ShapeUpgrade_UnifySameDomain unify(shape, true, true, false);
        unify.KeepShapes(kept);
        unify.Build();
        const TopoDS_Shape unified = unify.Shape();
        if (!unified.IsNull() && BRepCheck_Analyzer(unified, true).IsValid()) {
            steps.Merge(unify.History());
            return unified;
        }
    } catch (const Standard_Failure&) {
        // The shape before the merge is valid, only less tidy.
    }
    return shape;
}

/// Finds how far the pieces reach
std::string MeasurePieces(std::vector<Piece>& pieces, const ShapeMap& solids, const Bend& bend, double end, bool isFull,
                          double middle, double& top, const Handle(Bender) & bender) {
    for (Piece& piece : pieces) {
        piece.solid = solids.FindKey(static_cast<int>(&piece - pieces.data()) + 1);
        Bnd_Box box;
        BRepBndLib::AddOptimal(piece.solid.Moved(TopLoc_Location(bend.toLocal)), box, false, false);
        piece.part = box.CornerMax().X() <= bend.start + kNear ? Part::Before
                     : box.CornerMin().X() >= end - kNear      ? Part::Behind
                                                               : Part::Zone;
        piece.isLate = isFull && box.CornerMin().X() >= middle - kNear;
        if (piece.part == Part::Zone) {
            top = std::max(top, box.CornerMax().Z());
        }
        bender->Assign(piece.solid, piece.part);
    }
    if (top == -1.0e100) {
        return "Nothing of the body lies where it would bend";
    }
    if (top >= bend.radius - kNear) {
        return "The radius is too small. The body reaches the axis of the bend";
    }
    return {};
}

/// Puts the pieces of each side together
std::string JoinSides(std::vector<Piece>& pieces, const BRepTools_Modifier& modifier, ShapeList (&halves)[2], bool isLong) {
    for (Piece& piece : pieces) {
        piece.solid = modifier.ModifiedShape(piece.solid);
        BRepBndLib::Add(piece.solid, piece.box);
        halves[piece.isLate ? 1 : 0].Append(piece.solid);
        for (const Piece* other = pieces.data(); other != &piece; ++other) {
            const bool isNear = piece.part == Part::Zone || other->part == Part::Zone;
            if (piece.part != other->part && (isLong || !isNear) && !piece.box.IsOut(other->box)) {
                const auto overlap = KernelAdapter::SolidsOverlap(WrapShape(piece.solid), WrapShape(other->solid));
                if (!overlap || overlap.value) {
                    return "The bent body would cut into itself";
                }
            }
        }
    }
    return {};
}

void KeepHistory(TopologyHistory* history, const TopoDS_Shape& body, const TopoDS_Shape& joined, const BRepTools_History& steps) {
    if (history != nullptr) {
        *history = {};
        for (const TopAbs_ShapeEnum type : {TopAbs_FACE, TopAbs_EDGE}) {
            const ShapeMap before = SubShapes(body, type);
            const ShapeMap after = SubShapes(joined, type);
            for (int i = 1; i <= before.Extent(); ++i) {
                std::vector<int>& images = (type == TopAbs_FACE ? history->faces : history->edges).emplace_back();
                for (const TopoDS_Shape& image : NowOf(steps, before.FindKey(i))) {
                    if (const int index = after.FindIndex(image); index > 0) {
                        images.push_back(index - 1);
                    }
                }
                std::sort(images.begin(), images.end());
                images.erase(std::unique(images.begin(), images.end()), images.end());
            }
        }
    }
}

Out BendChecked(const TopoDS_Shape& body, const BendSpec& spec, const Bend& bend, TopologyHistory* history) {
    // Divide the body where the bent zone starts and ends. A full turn meets itself, which no solid may
    // do, so its zone gets two halves that are joined like two bodies.
    const double end = bend.start + bend.length;
    const double middle = 0.5 * (bend.start + end);
    const bool isFull = bend.length > bend.radius * (2.0 * std::numbers::pi - kExact);
    const bool isLong = bend.length > bend.radius * (std::numbers::pi + kExact);
    ShapeList objects;
    objects.Append(body);
    BRepBuilderAPI_Copy copy(body, false);
    BRepTools_History steps(objects, copy);
    objects.First() = copy.Shape();
    Bnd_Box bounds;
    BRepBndLib::Add(body, bounds);
    const double reach = std::sqrt(bounds.SquareExtent()) + bounds.CornerMin().Distance(ToPoint(spec.point)) + bend.length;
    ShapeList cuts;
    for (const double x : {bend.start, end, middle}) {
        if (x != middle || isFull) {
            const gp_Pln across(gp_Ax3(gp_Pnt(x, 0.0, 0.0), gp::DX()).Transformed(bend.toWorld));
            cuts.Append(BRepBuilderAPI_MakeFace(across, -reach, reach, -reach, reach).Face());
        }
    }
    BRepAlgoAPI_Splitter splitter;
    splitter.SetArguments(objects);
    splitter.SetTools(cuts);
    splitter.Build();
    if (!splitter.IsDone() || splitter.HasErrors()) {
        return Out::Failure("The body could not be divided at the bend");
    }
    steps.Merge(BRepTools_History(objects, splitter));

    // Sort the pieces.
    Handle(Bender) bender = new Bender(bend);
    const ShapeMap solids = SubShapes(splitter.Shape(), TopAbs_SOLID);
    std::vector<Piece> pieces(static_cast<std::size_t>(solids.Extent()));
    double top = -1.0e100;
    if (const std::string problem = MeasurePieces(pieces, solids, bend, end, isFull, middle, top, bender); !problem.empty()) {
        return Out::Failure(problem);
    }

    // Bend.
    BRepTools_Modifier modifier(splitter.Shape());
    modifier.Perform(bender);
    if (!modifier.IsDone() || bender->Worst() > 1.0e-4) {
        return Out::Failure("This body cannot be bent accurately enough");
    }
    for (const TopoDS_Shape& fitted : bender->Fitted()) {
        ShapeFix_ShapeTolerance().LimitTolerance(modifier.ModifiedShape(fitted), std::max(kLoose, 4.0 * bender->Worst()));
    }
    BRepTools_History bent;
    for (const TopAbs_ShapeEnum type : {TopAbs_FACE, TopAbs_EDGE}) {
        for (TopExp_Explorer it(splitter.Shape(), type); it.More(); it.Next()) {
            if (!modifier.ModifiedShape(it.Current()).IsSame(it.Current())) {
                bent.AddModified(it.Current(), modifier.ModifiedShape(it.Current()));
            }
        }
    }
    steps.Merge(bent);

    // The parts must not run into each other. Neighbours can only do so behind half a turn.
    ShapeList halves[2];
    if (const std::string problem = JoinSides(pieces, modifier, halves, isLong); !problem.empty()) {
        return Out::Failure(problem);
    }

    // Join the pieces again.
    TopoDS_Shape joined = Joined(halves[halves[0].IsEmpty() ? 1 : 0]);
    if (!halves[0].IsEmpty() && !halves[1].IsEmpty()) {
        ShapeList both;
        both.Append(joined);
        both.Append(Joined(halves[1]));
        BRepAlgoAPI_Fuse fuse(both.First(), both.Last());
        if (!fuse.IsDone() || SubShapes(fuse.Shape(), TopAbs_SOLID).Extent() != 1) {
            return Out::Failure("The bent body would cut into itself");
        }
        steps.Merge(BRepTools_History(both, fuse));
        joined = SubShapes(fuse.Shape(), TopAbs_SOLID).FindKey(1);
    }
    if (!BRepCheck_Analyzer(joined, true).IsValid()) {
        return Out::Failure("The bent body is not a valid solid");
    }
    joined = Tidied(joined, body, steps);
    KeepHistory(history, body, joined, steps);
    return Out::Success(WrapShape(joined));
}

} // namespace

Result<Shape> BendSolid(const Shape& solid, const BendSpec& spec, TopologyHistory* history) {
    const TopoDS_Shape& body = UnwrapShape(solid);
    gp_Vec line = ToVector(spec.line);
    gp_Vec up = ToVector(spec.up);
    const double turn = std::abs(spec.angleDegrees) * std::numbers::pi / 180.0;
    if (SubShapes(body, TopAbs_SOLID).Extent() != 1) {
        return Out::Failure("Only one solid body can be bent");
    }
    if (!(turn > kExact) || turn > 2.0 * std::numbers::pi + kExact) {
        return Out::Failure("The bend angle must not be 0, and not more than 360 degrees");
    }
    if (!(spec.radius > kNear)) {
        return Out::Failure("The bend radius must be more than 0");
    }
    if (line.Magnitude() < kNear || up.Magnitude() < kNear) {
        return Out::Failure("The bend line and the direction of the bend must not be 0");
    }
    line.Normalize();
    up.Normalize();
    up -= line * up.Dot(line);
    if (up.Magnitude() < kNear) {
        return Out::Failure("The bend line must lie across the direction of the bend");
    }
    Bend bend;
    bend.toLocal.SetTransformation(gp_Ax3(ToPoint(spec.point), gp_Dir(spec.angleDegrees < 0.0 ? up.Reversed() : up),
                                          gp_Dir(spec.otherSide ? up.Crossed(line) : line.Crossed(up))));
    bend.toWorld = bend.toLocal.Inverted();
    bend.radius = spec.radius;
    bend.length = std::min(turn, 2.0 * std::numbers::pi) * spec.radius;
    bend.start = spec.centered ? -0.5 * bend.length : 0.0;
    return Guarded("The body could not be bent", [&]() -> Out { return BendChecked(body, spec, bend, history); });
}

} // namespace spark3d::kernel
