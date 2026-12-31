#include "view_parts.hpp"

#include "hidden_lines.hpp"
#include "vec.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBndLib.hxx>
#include <BRepLib.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_HLRToShape.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax2.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace spark3d::drawing::detail {

/// Points along a curve, close enough to it that the paper shows no corners.
std::vector<gp_Pnt> Sample(const BRepAdaptor_Curve& curve) {
    const double first = curve.FirstParameter();
    const double last = curve.LastParameter();
    std::vector<gp_Pnt> out;
    if (curve.GetType() == GeomAbs_Line) {
        return {curve.Value(first), curve.Value(last)};
    }
    if (curve.GetType() == GeomAbs_Circle || curve.GetType() == GeomAbs_Ellipse) {
        const int steps = std::max(4, static_cast<int>(std::ceil((last - first) / (kPi / 36.0))));
        for (int i = 0; i <= steps; ++i) {
            out.push_back(curve.Value(first + (last - first) * i / steps));
        }
        return out;
    }
    const double chord = curve.Value(first).Distance(curve.Value(0.5 * (first + last)));
    const GCPnts_QuasiUniformDeflection points(curve, std::max(1.0e-3, 2.0e-3 * chord));
    if (points.IsDone() && points.NbPoints() >= 2) {
        for (int i = 1; i <= points.NbPoints(); ++i) {
            out.push_back(points.Value(i));
        }
        return out;
    }
    for (int i = 0; i <= 24; ++i) {
        out.push_back(curve.Value(first + (last - first) * i / 24));
    }
    return out;
}

namespace {

void AddCurves(const TopoDS_Shape& found, LineClass line, std::vector<DrawnCurve>& out) {
    if (found.IsNull()) {
        return;
    }
    BRepLib::BuildCurves3d(found);
    for (TopExp_Explorer it(found, TopAbs_EDGE); it.More(); it.Next()) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(it.Current()));
        const double first = curve.FirstParameter();
        const double last = curve.LastParameter();
        if (!std::isfinite(first) || !std::isfinite(last) || last - first < 1.0e-12) {
            continue;
        }
        if (curve.GetType() == GeomAbs_Circle) {
            const gp_Circ circle = curve.Circle();
            const Vec2 center{circle.Location().X(), circle.Location().Y()};
            const bool leftTurn = circle.Axis().Direction().Z() > 0.0;
            const gp_Pnt begin = curve.Value(leftTurn ? first : last);
            const double start = std::atan2(begin.Y() - center.v, begin.X() - center.u);
            out.push_back({Arc(center, circle.Radius(), start, std::min(last - first, 2.0 * kPi)), line});
            continue;
        }
        Curve drawn;
        drawn.kind = curve.GetType() == GeomAbs_Line ? Curve::Kind::Line : Curve::Kind::Polyline;
        double length = 0.0;
        for (const auto& p : Sample(curve)) {
            drawn.points.push_back({p.X(), p.Y()});
            if (drawn.points.size() > 1) {
                length += Distance(drawn.points[drawn.points.size() - 2], drawn.points.back());
            }
        }
        if (length <= kSame) {
            continue;
        }
        // A circle seen from the side comes as a curve, but is a straight line.
        const Vec2 from = drawn.points.front();
        const Vec2 to = drawn.points.back();
        if (Distance(from, to) > length - kSame &&
            std::all_of(drawn.points.begin(), drawn.points.end(),
                        [&](const Vec2& p) { return Distance(p, Closest(p, from, to)) < kSame; })) {
            drawn.kind = Curve::Kind::Line;
            drawn.points = {from, to};
        }
        out.push_back({std::move(drawn), line});
    }
}

/// Drops lines that would be drawn on top of the same line, such as the far edges of a box behind
/// the near ones. The order of the classes decides which one stays.
void DropRepeated(std::vector<DrawnCurve>& curves) {
    using Key = std::tuple<int, long long, long long, long long, long long, long long, long long>;
    const auto round = [](double value) { return std::llround(value * 1.0e4); };
    std::set<Key> seen;
    std::erase_if(curves, [&](const DrawnCurve& drawn) {
        Vec2 a = drawn.curve.points.front();
        Vec2 b = drawn.curve.points.back();
        if (std::pair(round(a.u), round(a.v)) > std::pair(round(b.u), round(b.v))) {
            std::swap(a, b);
        }
        const Vec2 middle = drawn.curve.kind == Curve::Kind::Line ? Middle(a, b)
                                                                  : drawn.curve.points[drawn.curve.points.size() / 2];
        return !seen.insert({static_cast<int>(drawn.curve.kind == Curve::Kind::Line), round(a.u), round(a.v), round(b.u),
                             round(b.v), round(middle.u), round(middle.v)})
                    .second;
    });
}

/// Takes away what a stronger line covers: a visible line wins over a hidden one in the same place.
void DropCovered(std::vector<DrawnCurve>& curves) {
    std::vector<DrawnCurve> out;
    for (const auto& drawn : curves) {
        if (drawn.line == LineClass::Visible || drawn.curve.kind != Curve::Kind::Line) {
            out.push_back(drawn);
            continue;
        }
        const Vec2 from = drawn.curve.points.front();
        const double length = Distance(from, drawn.curve.points.back());
        const Vec2 along = Unit(Sub(drawn.curve.points.back(), from));
        std::vector<std::pair<double, double>> covered;
        for (const auto& other : curves) {
            if (other.line >= drawn.line || other.curve.kind != Curve::Kind::Line) {
                continue;
            }
            const Vec2 a = Sub(other.curve.points.front(), from);
            const Vec2 b = Sub(other.curve.points.back(), from);
            if (std::abs(Cross(along, a)) < kSame && std::abs(Cross(along, b)) < kSame) {
                const double one = Dot(along, a);
                const double two = Dot(along, b);
                covered.emplace_back(std::min(one, two), std::max(one, two));
            }
        }
        std::sort(covered.begin(), covered.end());
        double done = 0.0;
        const auto keep = [&](double to) {
            if (to - done > 10.0 * kSame) {
                out.push_back({Line(Add(from, Mul(along, done)), Add(from, Mul(along, to))), drawn.line});
            }
        };
        for (const auto& [low, high] : covered) {
            keep(std::min(low, length));
            done = std::max(done, high);
        }
        keep(length);
    }
    curves = std::move(out);
}

/// The lines of a view, from the exact surfaces.
std::vector<DrawnCurve> ExactLines(const TopoDS_Shape& shape, const Frame& frame) {
    std::vector<DrawnCurve> out;
    const opencascade::handle<HLRBRep_Algo> algorithm = new HLRBRep_Algo();
    algorithm->Add(shape);
    algorithm->Projector(HLRAlgo_Projector(gp_Ax2(gp_Pnt(0, 0, 0), Direction(TowardViewer(frame)), Direction(frame.right))));
    algorithm->Update();
    algorithm->Hide();
    HLRBRep_HLRToShape lines(algorithm);
    AddCurves(lines.VCompound(), LineClass::Visible, out);
    AddCurves(lines.OutLineVCompound(), LineClass::Visible, out);
    AddCurves(lines.Rg1LineVCompound(), LineClass::Tangent, out);
    AddCurves(lines.HCompound(), LineClass::Hidden, out);
    AddCurves(lines.OutLineHCompound(), LineClass::Hidden, out);
    return out;
}

} // namespace

void FindBounds(ViewGeometry& out) {
    out.low = {std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    out.high = {std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
    for (const auto& drawn : out.curves) {
        for (const auto& p : drawn.curve.points) {
            out.low = {std::min(out.low.u, p.u), std::min(out.low.v, p.v)};
            out.high = {std::max(out.high.u, p.u), std::max(out.high.v, p.v)};
        }
    }
    if (out.curves.empty()) {
        out.low = {};
        out.high = {};
    }
}

/// Adds the pieces of the trails that no part covers.
void AddTrails(const std::vector<Trail>& trails, const std::vector<TopoDS_Shape>& shown, const Frame& frame, ViewGeometry& out) {
    std::vector<Bnd_Box> boxes(shown.size());
    std::vector<IntCurvesFace_ShapeIntersector> hits(shown.size());
    for (std::size_t i = 0; i < shown.size(); ++i) {
        BRepBndLib::Add(shown[i], boxes[i]);
        hits[i].Load(shown[i], kSame);
    }
    const Vec3 toward = TowardViewer(frame);
    for (const auto& trail : trails) {
        if (Distance(Project(frame, trail.from), Project(frame, trail.to)) < kSame) {
            continue; // Seen from its end
        }
        const Vec3 way = Add(trail.to, Mul(trail.from, -1.0));
        const auto at = [&](double t) { return Add(trail.from, Mul(way, t)); };
        const auto isSeen = [&](double t) {
            const Vec3 place = at(t);
            for (std::size_t i = 0; i < shown.size(); ++i) {
                if (!boxes[i].IsOut(gp_Lin(Point(place), Direction(toward))) && FirstHit(hits[i], place, toward)) {
                    return false;
                }
            }
            return true;
        };
        constexpr int kSteps = 60;
        double start = 0.0;
        bool seen = isSeen(0.0);
        for (int i = 1; i <= kSteps; ++i) {
            const double t = static_cast<double>(i) / kSteps;
            const bool next = isSeen(t);
            double change = t;
            if (next != seen) {
                double before = static_cast<double>(i - 1) / kSteps;
                for (int halving = 0; halving < 12; ++halving) {
                    const double middle = 0.5 * (before + change);
                    (isSeen(middle) == seen ? before : change) = middle;
                }
            }
            if (seen && (next != seen || i == kSteps)) {
                out.curves.push_back({Line(Project(frame, at(start)), Project(frame, at(change))), LineClass::Trail});
            }
            if (next != seen) {
                start = change;
                seen = next;
            }
        }
    }
}

/// The lines of all shapes together. The result is how far a line can be from its edge.
double AddLines(const TopoDS_Shape& all, const Frame& frame, ViewGeometry& out) {
    double slack = 0.0;
    if (NeedsMesh(all)) {
        auto found = LinesFromMesh(all, frame);
        out.curves = std::move(found.curves);
        slack = found.slack;
    } else {
        out.curves = ExactLines(all, frame);
    }
    DropRepeated(out.curves);
    DropCovered(out.curves);
    return slack;
}

/// The outlines of the moving parts in their other positions, on top of everything.
void AddOverlays(const Cuts& cuts, const Frame& frame, ViewGeometry& out) {
    for (const auto& moved : cuts.overlays) {
        if (moved->empty()) {
            continue;
        }
        TopoDS_Compound all;
        BRep_Builder builder;
        builder.MakeCompound(all);
        for (const auto& shape : *moved) {
            builder.Add(all, shape);
        }
        ViewGeometry lines;
        AddLines(all, frame, lines);
        for (auto& drawn : lines.curves) {
            if (drawn.line == LineClass::Visible) {
                out.curves.push_back({std::move(drawn.curve), LineClass::Overlay});
            }
        }
    }
    if (!cuts.overlays.empty()) {
        FindBounds(out);
    }
}

} // namespace spark3d::drawing::detail
