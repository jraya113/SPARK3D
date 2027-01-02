#include "spark3d/kernel/solid_options.hpp"

#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomAbs_JoinType.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Law_Interpol.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_HArray1.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;
constexpr double kRadians = std::numbers::pi / 180.0;

/// A closed flat wire moved outwards, or inwards for a negative distance. Null when nothing is left.
TopoDS_Wire Widened(const TopoDS_Wire& loop, double distance) {
    if (std::abs(distance) < kNear) {
        return loop;
    }
    BRepOffsetAPI_MakeOffset offset(loop, GeomAbs_Intersection);
    offset.Perform(distance);
    const ShapeMap found = SubShapes(offset.IsDone() ? offset.Shape() : TopoDS_Shape(), TopAbs_WIRE);
    return found.Extent() == 1 ? TopoDS::Wire(found.FindKey(1)) : TopoDS_Wire();
}

/// How far out and in the two sides of a wall lie from its line.
std::pair<double, double> SidesOf(double thickness, WallSide side) {
    switch (side) {
    case WallSide::Outside: return {thickness, 0.0};
    case WallSide::Inside: return {0.0, thickness};
    case WallSide::Middle: break;
    }
    return {0.5 * thickness, 0.5 * thickness};
}

/// True when the direction changes abruptly somewhere along the wire.
bool HasCorner(const TopoDS_Wire& wire) {
    std::optional<gp_Dir> last;
    for (BRepTools_WireExplorer it(wire); it.More(); it.Next()) {
        const BRepAdaptor_Curve curve(it.Current());
        const bool reversed = it.Current().Orientation() == TopAbs_REVERSED;
        gp_Pnt at;
        gp_Vec way;
        curve.D1(reversed ? curve.LastParameter() : curve.FirstParameter(), at, way);
        const gp_Dir begins(reversed ? way.Reversed() : way);
        if (last && last->Angle(begins) > 0.01) {
            return true;
        }
        curve.D1(reversed ? curve.FirstParameter() : curve.LastParameter(), at, way);
        last = gp_Dir(reversed ? way.Reversed() : way);
    }
    return false;
}

/// A line that winds around the path. The frame that it turns in does not spin by itself.
/// `twist` gives the angle in degrees for each part of the length.
TopoDS_Wire WindAround(const TopoDS_Wire& path, const std::function<double(double)>& twist) {
    const BRepAdaptor_CompCurve curve(path);
    const double first = curve.FirstParameter();
    const double length = GCPnts_AbscissaPoint::Length(curve);
    double sum = 0.0;
    constexpr int kLook = 200;
    double most = 0.0; // The fastest turn decides how close the points must lie.
    for (int i = 0; i < kLook; ++i) {
        const double step = std::abs(twist(static_cast<double>(i + 1) / kLook) - twist(static_cast<double>(i) / kLook));
        sum += step;
        most = std::max(most, step);
    }
    const int pieces = std::clamp(static_cast<int>(std::ceil(std::max(sum, 0.5 * most * kLook) / 6.0)), 48, 12000);
    // Close to the path, where a tight bend cannot fold it over.
    const double radius = std::min(1.0, 0.01 * length);

    Handle(NCollection_HArray1<gp_Pnt>) points = new NCollection_HArray1<gp_Pnt>(1, pieces + 1);
    gp_Pnt at;
    gp_Vec way;
    curve.D1(first, at, way);
    way.Normalize();
    gp_Vec aside = gp_Vec(gp_Ax2(at, gp_Dir(way)).XDirection());
    for (int i = 0; i <= pieces; ++i) {
        if (i > 0) {
            const GCPnts_AbscissaPoint place(curve, length * i / pieces, first);
            const gp_Pnt before = at;
            const gp_Vec old = way;
            curve.D1(place.Parameter(), at, way);
            way.Normalize();
            // Two reflections carry the frame along without spin.
            const gp_Vec step(before, at);
            const double c = step.SquareMagnitude();
            const gp_Vec mirrored = aside - step * (2.0 * step.Dot(aside) / c);
            const gp_Vec turned = old - step * (2.0 * step.Dot(old) / c);
            const gp_Vec rest = way - turned;
            const double d = rest.SquareMagnitude();
            aside = d < 1.0e-24 ? mirrored : mirrored - rest * (2.0 * rest.Dot(mirrored) / d);
            aside = (aside - way * aside.Dot(way)).Normalized();
        }
        const double angle = twist(static_cast<double>(i) / pieces) * kRadians;
        const gp_Vec out = aside * std::cos(angle) + way.Crossed(aside) * std::sin(angle);
        points->SetValue(i + 1, at.Translated(out * radius));
    }
    GeomAPI_Interpolate line(points, false, 1.0e-9);
    line.Perform();
    return line.IsDone() ? BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(line.Curve()).Edge()).Wire() : TopoDS_Wire();
}

/// The path as one smooth edge.
TopoDS_Wire OneEdge(const TopoDS_Wire& path) {
    const ShapeMap edges = SubShapes(path, TopAbs_EDGE);
    if (edges.Extent() == 1 && edges.FindKey(1).Orientation() != TopAbs_REVERSED && path.Orientation() != TopAbs_REVERSED) {
        return path;
    }
    const BRepAdaptor_CompCurve curve(path);
    const double length = GCPnts_AbscissaPoint::Length(curve);
    constexpr int kPieces = 100;
    Handle(NCollection_HArray1<gp_Pnt>) points = new NCollection_HArray1<gp_Pnt>(1, kPieces + 1);
    for (int i = 0; i <= kPieces; ++i) {
        points->SetValue(i + 1, curve.Value(GCPnts_AbscissaPoint(curve, length * i / kPieces, curve.FirstParameter()).Parameter()));
    }
    GeomAPI_Interpolate line(points, false, 1.0e-9);
    line.Perform();
    return line.IsDone() ? BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(line.Curve()).Edge()).Wire() : TopoDS_Wire();
}

/// How far the rail is from the path, which is one edge, all along it, compared with its start. Null when it does not reach that far.
Handle(Law_Function) ScaleBeside(const TopoDS_Wire& path, const TopoDS_Wire& rail) {
    const BRepAdaptor_Curve curve(TopoDS::Edge(SubShapes(path, TopAbs_EDGE).FindKey(1))); // The sweep counts in its parameters.
    const BRepAdaptor_CompCurve beside(rail);
    const double from = beside.FirstParameter();
    constexpr int kSteps = 400;
    const double step = (beside.LastParameter() - from) / kSteps;
    constexpr int kPieces = 60;
    NCollection_Array1<gp_Pnt2d> scales(1, kPieces + 1);
    std::optional<gp_Pnt> last;
    double begin = 0.0;
    for (int i = 0; i <= kPieces; ++i) {
        const double at = curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / kPieces;
        gp_Pnt here;
        gp_Vec way;
        curve.D1(at, here, way);
        way.Normalize();
        const auto height = [&](double place) { return gp_Vec(here, beside.Value(place)).Dot(way); };
        // The crossing with the level of this point that is closest to the one before
        std::optional<gp_Pnt> found;
        const auto offer = [&](const gp_Pnt& point) {
            const gp_Pnt& near = last ? *last : here;
            if (!found || point.Distance(near) < found->Distance(near)) {
                found = point;
            }
        };
        for (const double end : {from, beside.LastParameter()}) {
            if (std::abs(height(end)) < 0.01) { // Hand-drawn rails end only roughly level with the path.
                offer(beside.Value(end));
            }
        }
        for (int k = 0; k < kSteps; ++k) {
            double low = from + step * k;
            double high = from + step * (k + 1); // The same number as the next `low`, so that no crossing gets lost
            const bool rises = height(low) < 0.0;
            if (rises == (height(high) < 0.0)) {
                continue;
            }
            for (int half = 0; half < 40; ++half) {
                const double middle = 0.5 * (low + high);
                ((height(middle) < 0.0) == rises ? low : high) = middle;
            }
            offer(beside.Value(0.5 * (low + high)));
        }
        const double distance = found ? found->Distance(here) : 0.0;
        if (distance < 1.0e-3) {
            return {};
        }
        begin = i == 0 ? distance : begin;
        last = found;
        scales.SetValue(i + 1, gp_Pnt2d(at, distance / begin));
    }
    Handle(Law_Interpol) law = new Law_Interpol();
    law->Set(scales, false);
    return law;
}

/// The sizes of a law along the path, which is one edge.
Handle(Law_Function) ScaleOf(const TopoDS_Wire& path, const SweepLaw& law) {
    const BRepAdaptor_Curve curve(TopoDS::Edge(SubShapes(path, TopAbs_EDGE).FindKey(1)));
    const double first = curve.FirstParameter();
    const double whole = GCPnts_AbscissaPoint::Length(curve, 1.0e-6);
    constexpr int kPieces = 100;
    NCollection_Array1<gp_Pnt2d> scales(1, kPieces + 1);
    for (int i = 0; i <= kPieces; ++i) {
        const double at = first + (curve.LastParameter() - first) * i / kPieces;
        const double part = i == 0 ? 0.0 : GCPnts_AbscissaPoint::Length(curve, first, at, 1.0e-6) / whole;
        scales.SetValue(i + 1, gp_Pnt2d(at, LawAt(law, part).scale));
    }
    Handle(Law_Interpol) sizes = new Law_Interpol();
    sizes->Set(scales, false);
    return sizes;
}

struct Guide {
    TopoDS_Wire line; // Null without one
    Handle(Law_Function) scale; // How large the profile is along the path. Null when it keeps its size
    const char* failure = nullptr; // What to say when it does not work
};

/// One closed wire along the path. `shrink` is how much smaller it gets on all sides.
Out SweepLoop(const TopoDS_Wire& loop, const TopoDS_Wire& path, const Guide& guide, double shrink) {
    const auto start = [&](BRepOffsetAPI_MakePipeShell& pipe) {
        if (guide.line.IsNull()) {
            pipe.SetMode(false);
            pipe.SetTransitionMode(BRepBuilderAPI_RightCorner);
        } else {
            pipe.SetMode(guide.line, false, BRepFill_NoContact);
        }
        if (guide.scale.IsNull()) {
            pipe.Add(loop, false, false);
        } else {
            pipe.SetLaw(loop, guide.scale, false, false);
        }
    };
    const auto failed = [&](const BRepOffsetAPI_MakePipeShell& pipe) {
        return Out::Failure(guide.failure != nullptr ? guide.failure : PipeError(pipe.GetStatus()));
    };
    BRepOffsetAPI_MakePipeShell pipe(path);
    start(pipe);
    if (!pipe.IsReady()) {
        return failed(pipe);
    }
    pipe.Build();
    if (!pipe.IsDone()) {
        return failed(pipe);
    }
    if (std::abs(shrink) < kNear) {
        if (!pipe.MakeSolid()) {
            return failed(pipe);
        }
        TopoDS_Shape swept = pipe.Shape();
        OrientSolid(swept);
        return Checked(swept, guide.failure != nullptr ? guide.failure : PipeError(BRepBuilderAPI_PipeNotDone));
    }

    // The end that the plain sweep arrives at says where the smaller one goes.
    const char* tooMuch = "The taper is too large for the length of this path";
    const ShapeMap ends = SubShapes(pipe.LastShape(), TopAbs_WIRE);
    const TopoDS_Wire end = ends.Extent() == 1 ? Widened(TopoDS::Wire(ends.FindKey(1)), -shrink) : TopoDS_Wire();
    if (end.IsNull()) {
        return Out::Failure(tooMuch);
    }
    BRepOffsetAPI_MakePipeShell tapered(path);
    start(tapered);
    tapered.Add(end, false, false);
    if (!tapered.IsReady()) {
        return Out::Failure(tooMuch);
    }
    tapered.Build();
    if (!tapered.IsDone() || !tapered.MakeSolid()) {
        return Out::Failure(tooMuch);
    }
    TopoDS_Shape swept = tapered.Shape();
    OrientSolid(swept);
    return Checked(swept, tooMuch);
}

} // namespace

Result<Shape> BandAlong(const TopoDS_Wire& line, const gp_Pln& plane, double left, double right, const char* failure) {
    const WireEnds ends = EndsOf(line);
    const gp_Vec normal(plane.Axis().Direction());
    const gp_Vec across = normal.Crossed(ends.startDirection).Normalized();
    const bool isStraight = IsStraight(line);
    std::array<TopoDS_Wire, 2> sides;
    for (std::size_t i = 0; i < 2; ++i) {
        const double distance = i == 0 ? left : -right;
        if (std::abs(distance) < kNear) {
            sides[i] = line;
            continue;
        }
        if (isStraight) {
            // A straight line lies in many planes, and the offset would pick any of them.
            gp_Trsf aside;
            aside.SetTranslation(across * distance);
            sides[i] = TopoDS::Wire(BRepBuilderAPI_Transform(line, aside, true).Shape());
            continue;
        }
        for (const double turn : {1.0, -1.0}) {
            BRepOffsetAPI_MakeOffset offset(line, GeomAbs_Intersection, true);
            offset.Perform(turn * distance);
            const ShapeMap found = SubShapes(offset.IsDone() ? offset.Shape() : TopoDS_Shape(), TopAbs_WIRE);
            if (found.Extent() != 1) {
                continue;
            }
            const TopoDS_Wire side = TopoDS::Wire(found.FindKey(1));
            const WireEnds made = EndsOf(side);
            const gp_Pnt wanted = ends.start.Translated(across * distance);
            if (std::min(made.start.Distance(wanted), made.end.Distance(wanted)) < 1.0e-3 * std::abs(distance) + kNear) {
                sides[i] = side;
                break;
            }
        }
        if (sides[i].IsNull()) {
            return Out::Failure(failure);
        }
    }
    const WireEnds a = EndsOf(sides[0]);
    WireEnds b = EndsOf(sides[1]);
    if (a.start.Distance(b.start) > a.start.Distance(b.end)) {
        std::swap(b.start, b.end);
    }
    Handle(NCollection_HSequence<TopoDS_Shape>) edges = new NCollection_HSequence<TopoDS_Shape>();
    for (const auto& side : sides) {
        const ShapeMap parts = SubShapes(side, TopAbs_EDGE);
        for (int i = 1; i <= parts.Extent(); ++i) {
            edges->Append(parts.FindKey(i));
        }
    }
    edges->Append(BRepBuilderAPI_MakeEdge(a.start, b.start).Edge());
    edges->Append(BRepBuilderAPI_MakeEdge(a.end, b.end).Edge());
    const auto band = ChainOf(edges);
    if (!band) {
        return Out::Failure(failure);
    }
    const BRepBuilderAPI_MakeFace face(plane, TopoDS::Wire(UnwrapShape(band.value)), true);
    return face.IsDone() ? Out::Success(WrapShape(face.Face())) : Out::Failure(failure);
}

Result<Shape> WallAroundFaces(const Shape& faces, double thickness, WallSide side) {
    return Guarded("The wall could not be built", [&]() -> Out {
        const auto plane = PlaneOf(UnwrapShape(faces));
        if (!plane || thickness <= kNear) {
            return Out::Failure("The wall needs a thickness");
        }
        const auto [out, in] = SidesOf(thickness, side);
        TopoDS_Compound walls;
        BRep_Builder().MakeCompound(walls);
        const TopoDS_Shape profile = CopyOf(UnwrapShape(faces));
        const ShapeMap loops = SubShapes(profile, TopAbs_WIRE);
        for (int i = 1; i <= loops.Extent(); ++i) {
            const TopoDS_Wire loop = TopoDS::Wire(loops.FindKey(i).Oriented(TopAbs_FORWARD));
            const TopoDS_Wire outer = Widened(loop, out);
            const TopoDS_Wire inner = Widened(loop, -in);
            if (outer.IsNull() || inner.IsNull()) {
                return Out::Failure("The wall is too thick for this profile");
            }
            const TopoDS_Face whole = BRepBuilderAPI_MakeFace(*plane, outer, true).Face();
            BRepAlgoAPI_Cut ring(whole, BRepBuilderAPI_MakeFace(*plane, inner, true).Face());
            const ShapeMap found = SubShapes(ring.IsDone() ? ring.Shape() : TopoDS_Shape(), TopAbs_FACE);
            if (found.Extent() != 1 || SubShapes(found.FindKey(1), TopAbs_WIRE).Extent() != 2) {
                return Out::Failure("The wall is too thick for this profile");
            }
            BRep_Builder().Add(walls, found.FindKey(1));
        }
        return Out::Success(WrapShape(walls));
    });
}

Result<Shape> WallAlongLine(
    const std::vector<ProfileCurve>& curves, const Plane3& plane, double thickness, WallSide side) {
    return Guarded("The wall could not be built", [&]() -> Out {
        if (thickness <= kNear) {
            return Out::Failure("The wall needs a thickness");
        }
        const auto line = MakePath(curves, plane);
        if (!line) {
            return Out::Failure("Draw one line without branches for the wall");
        }
        const auto [left, right] = SidesOf(thickness, side);
        return BandAlong(TopoDS::Wire(UnwrapShape(line.value)), gp_Pln(ToPoint(plane.origin), ToDirection(plane.normal)),
                         left, right, "The wall is too thick for its bends");
    });
}

namespace {

/// Sweeps faces along a path with a law or a guide
class GuidedSweep {
public:
    GuidedSweep(const Shape& faces, const Shape& path, const SweepSpec& spec) : faces_(faces), path_(path), spec_(spec) {}

    Result<Shape> Run();

private:
    std::string ReadProfile();
    std::string SetLaw();

    const Shape& faces_;
    const Shape& path_;
    const SweepSpec& spec_;
    std::optional<gp_Pln> plane_;
    TopoDS_Wire spine_;
    WireEnds ends_;
    bool isClosed_ = false;
    TopoDS_Shape profile_;
    bool twists_ = false;
    bool tapers_ = false;
    Guide guide_;
};

Result<Shape> GuidedSweep::Run() {
    {
        plane_ = PlaneOf(UnwrapShape(faces_));
        if (!plane_ || path_.IsNull()) {
            return Out::Failure("A sweep needs a flat profile and a path");
        }
        spine_ = TopoDS::Wire(UnwrapShape(path_));
        ends_ = EndsOf(spine_);
        isClosed_ = ends_.start.Distance(ends_.end) < kNear;
        if (const std::string problem = ReadProfile(); !problem.empty()) {
            return Out::Failure(problem);
        }
        if (const std::string problem = SetLaw(); !problem.empty()) {
            return Out::Failure(problem);
        }
        const double shrink =
            tapers_ ? GCPnts_AbscissaPoint::Length(BRepAdaptor_CompCurve(spine_)) * std::tan(spec_.taperDegrees * kRadians) : 0.0;

        std::vector<Shape> solids;
        const ShapeMap all = SubShapes(profile_, TopAbs_FACE);
        for (int i = 1; i <= all.Extent(); ++i) {
            const TopoDS_Face face = TopoDS::Face(all.FindKey(i));
            const TopoDS_Wire outer = BRepTools::OuterWire(face);
            auto solid = SweepLoop(outer, spine_, guide_, shrink);
            const ShapeMap wires = SubShapes(face, TopAbs_WIRE);
            for (int w = 1; solid && w <= wires.Extent(); ++w) {
                if (wires.FindKey(w).IsSame(outer)) {
                    continue;
                }
                const auto hole = SweepLoop(TopoDS::Wire(wires.FindKey(w)), spine_, guide_, -shrink); // Holes get larger.
                solid = hole ? KernelAdapter::Boolean(solid.value, hole.value, BooleanOp::Cut) : hole;
            }
            if (!solid) {
                return solid;
            }
            solids.push_back(solid.value);
        }
        return UniteSolids(solids);
    }
}

std::string GuidedSweep::ReadProfile() {
    // Twist and taper start at the profile, whichever way the path was drawn.
    profile_ = CopyOf(UnwrapShape(faces_));
    const auto apart = [&](const gp_Pnt& end) {
        return BRepExtrema_DistShapeShape(BRepBuilderAPI_MakeVertex(end).Vertex(), profile_).Value();
    };
    const bool turned = !isClosed_ && apart(ends_.end) + kNear < apart(ends_.start);
    if (turned) {
        spine_ = TopoDS::Wire(spine_.Reversed());
    }
    const gp_Vec tangent = turned ? ends_.endDirection : ends_.startDirection;
    if (std::abs(tangent.Dot(gp_Vec(plane_->Axis().Direction()))) < 0.02 * tangent.Magnitude()) {
        return "The path runs along the plane of the profile. Draw it on another plane";
    }
    twists_ = std::abs(spec_.twistDegrees) > 1.0e-9;
    tapers_ = std::abs(spec_.taperDegrees) > 1.0e-9;
    if (!spec_.rail.IsNull() && (twists_ || tapers_)) {
        return "A sweep with a guide rail cannot have a twist or a taper as well";
    }
    if (isClosed_ && (twists_ || tapers_)) {
        return "A twist or a taper needs a path with two ends";
    }
    if (tapers_ && HasCorner(spine_)) {
        return "A taper needs a path without sharp corners";
    }
    if (std::abs(spec_.taperDegrees) >= 89.0) {
        return "The taper must be less than 89 degrees";
    }
    return {};
}

std::string GuidedSweep::SetLaw() {
    if (const auto& rows = spec_.law.points; !rows.empty()) {
        if (twists_ || tapers_ || !spec_.rail.IsNull()) {
            return "A table of size and twist cannot be used with a guide rail, a twist or a taper";
        }
        if (auto problem = CheckLaw(rows); !problem.empty()) {
            return problem;
        }
        if (isClosed_ || HasCorner(spine_)) {
            return "A table of size and twist needs a path with two ends and no sharp corners";
        }
        spine_ = OneEdge(spine_);
        if (spine_.IsNull()) {
            return "The path is too uneven for a table of size and twist";
        }
        guide_.failure = "The profile cannot change this much along this path";
        if (std::any_of(rows.begin(), rows.end(), [&](const LawPoint& p) { return p.twistDegrees != rows.front().twistDegrees; })) {
            guide_.line = WindAround(spine_, [&](double part) { return LawAt(spec_.law, part).twistDegrees; });
        }
        if (std::any_of(rows.begin(), rows.end(), [](const LawPoint& p) { return p.scale != 1.0; })) {
            guide_.scale = ScaleOf(spine_, spec_.law);
        }
    } else if (twists_) {
        if (HasCorner(spine_)) {
            return "A twist needs a path without sharp corners";
        }
        guide_.line = WindAround(spine_, [&](double part) { return spec_.twistDegrees * part; });
        guide_.failure = "The profile cannot twist this much along this path";
    } else if (!spec_.rail.IsNull()) {
        guide_.line = TopoDS::Wire(UnwrapShape(spec_.rail));
        guide_.failure = "The profile cannot follow this guide rail. It must run beside the whole path";
        if (spec_.scaleToRail) {
            if (isClosed_ || HasCorner(spine_)) {
                return "Scaling to a guide rail needs a path with two ends and no sharp corners";
            }
            spine_ = OneEdge(spine_);
            guide_.scale = spine_.IsNull() ? Handle(Law_Function)() : ScaleBeside(spine_, guide_.line);
            if (guide_.scale.IsNull()) {
                return guide_.failure;
            }
        }
    }
    return {};
}

} // namespace

Result<Shape> SweepFacesWith(const Shape& faces, const Shape& path, const SweepSpec& spec) {
    return Guarded("The profile could not be swept", [&]() { return GuidedSweep(faces, path, spec).Run(); });
}

} // namespace spark3d::kernel
