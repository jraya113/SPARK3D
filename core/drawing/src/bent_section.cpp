// Sections whose cutting line has bends, and half sections.

#include "bent_section.hpp"

#include "vec.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <Bnd_Box.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Edge.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::drawing::detail {

namespace {

constexpr double kSame = 1.0e-4;

using Spans = std::vector<std::pair<double, double>>;

Vec3 InModel(const Frame& frame, const Vec2& at) {
    return Add(Mul(frame.right, at.u), Mul(frame.up, at.v));
}

bool IsAlong(const Vec2& stretch, const Vec2& viewer) {
    return std::abs(Cross(Unit(stretch), viewer)) < 1.0e-9;
}

/// Goes from an end of the line to the far side of the viewer. `away` leads out of the line, and `aside` out of the
/// line across the viewer.
void GoAround(const Vec2& end, const Vec2& away, const Vec2& aside, const Vec2& viewer, double far, std::vector<Vec2>& out) {
    if (!IsAlong(away, viewer)) {
        out.push_back(Add(Add(end, Mul(away, far)), Mul(viewer, 4.0 * far)));
    } else if (Dot(away, viewer) < 0.0) {
        out.push_back(Add(Add(end, Mul(away, far)), Mul(aside, 2.0 * far)));
        out.push_back(Add(out.back(), Mul(viewer, 5.0 * far)));
    }
}

/// The corners of what is taken away. Those of the line come first, in their order, but its ends lie `far` outside.
std::vector<Vec2> TakenArea(const BentCut& cut, double far) {
    std::vector<Vec2> out = cut.line;
    const std::size_t count = out.size();
    const Vec2 first = Unit(Sub(cut.line[0], cut.line[1]));
    const Vec2 last = Unit(Sub(cut.line[count - 1], cut.line[count - 2]));
    out.front() = Add(out.front(), Mul(first, far));
    out.back() = Add(out.back(), Mul(last, far));
    Vec2 along = Left(cut.viewer);
    if (Dot(along, Sub(cut.line.back(), cut.line.front())) < 0.0) {
        along = Mul(along, -1.0);
    }
    std::vector<Vec2> atStart;
    GoAround(cut.line.back(), last, along, cut.viewer, far, out);
    GoAround(cut.line.front(), first, Mul(along, -1.0), cut.viewer, far, atStart);
    out.insert(out.end(), atStart.rbegin(), atStart.rend());
    return out;
}

Spans Common(const Spans& a, const Spans& b) {
    Spans out;
    for (const auto& one : a) {
        for (const auto& two : b) {
            if (const std::pair both{std::max(one.first, two.first), std::min(one.second, two.second)}; both.second > both.first + kSame) {
                out.push_back(both);
            }
        }
    }
    return out;
}

/// Where outlines run along the line through `at`, measured from there.
Spans On(const std::vector<std::pair<Vec2, Vec2>>& outline, const Vec2& at, const Vec2& along, double within) {
    Spans out;
    for (const auto& [from, to] : outline) {
        const Vec2 a = Sub(from, at);
        const Vec2 b = Sub(to, at);
        if (std::abs(Cross(along, a)) < within && std::abs(Cross(along, b)) < within) {
            const double one = Dot(along, a);
            const double two = Dot(along, b);
            if (std::abs(one - two) > kSame) {
                out.emplace_back(std::min(one, two), std::max(one, two));
            }
        }
    }
    return out;
}

void TakeAway(std::vector<DrawnCurve>& curves, const Vec2& at, const Vec2& along, Spans spans, double within) {
    std::sort(spans.begin(), spans.end());
    std::vector<DrawnCurve> out;
    for (auto& drawn : curves) {
        const Vec2 from = drawn.curve.points.front();
        const Vec2 to = drawn.curve.points.back();
        const bool isOn = drawn.curve.kind != Curve::Kind::Arc &&
                          std::all_of(drawn.curve.points.begin(), drawn.curve.points.end(), [&](const Vec2& p) { return std::abs(Cross(along, Sub(p, at))) < within; });
        if (!isOn) {
            out.push_back(std::move(drawn));
            continue;
        }
        const auto [low, high] = std::minmax({Dot(along, Sub(from, at)), Dot(along, Sub(to, at))});
        double done = low;
        const auto keep = [&](double until) {
            if (until - done > std::max(10.0 * kSame, within)) {
                out.push_back({Line(Add(at, Mul(along, done)), Add(at, Mul(along, until))), drawn.line});
            }
        };
        for (const auto& [start, end] : spans) {
            keep(std::min(start, high));
            done = std::max(done, end);
        }
        keep(high);
    }
    curves = std::move(out);
}

} // namespace

bool IsTaken(const BentCut& cut, const Vec3& point) {
    const Vec2 at = Project(cut.parent, point);
    double far = 1.0 + Distance(at, cut.line.front());
    for (const auto& p : cut.line) {
        far += Distance(p, cut.line.front());
    }
    const auto area = TakenArea(cut, far);
    bool isInside = false;
    for (std::size_t i = 0; i < area.size(); ++i) {
        const Vec2& a = area[i];
        const Vec2& b = area[(i + 1) % area.size()];
        if (Distance(at, Closest(at, a, b)) < kSame) {
            return false;
        }
        if ((a.v > at.v) != (b.v > at.v) && at.u < a.u + (at.v - a.v) / (b.v - a.v) * (b.u - a.u)) {
            isInside = !isInside;
        }
    }
    return isInside;
}

BentResult CutAlong(const TopoDS_Shape& shape, const BentCut& cut) {
    BentResult out{shape, std::vector<std::vector<TopoDS_Shape>>(cut.line.size() - 1)};
    Bnd_Box bounds;
    BRepBndLib::Add(shape, bounds);
    if (bounds.IsVoid()) {
        return out;
    }
    const gp_Pnt low = bounds.CornerMin();
    const gp_Pnt high = bounds.CornerMax();
    const Vec3 middle{0.5 * (low.X() + high.X()), 0.5 * (low.Y() + high.Y()), 0.5 * (low.Z() + high.Z())};
    const Vec3 toward = TowardViewer(cut.parent);
    double far = 1.0 + low.Distance(high);
    const double deep = far;
    for (const auto& p : cut.line) {
        far = std::max(far, 1.0 + low.Distance(high) + Distance(p, Project(cut.parent, middle)));
    }
    const auto area = TakenArea(cut, far);
    BRepBuilderAPI_MakePolygon polygon;
    for (const auto& p : area) {
        const Vec3 at = Add(InModel(cut.parent, p), Mul(toward, Dot(toward, middle) - deep));
        polygon.Add(gp_Pnt(at.x, at.y, at.z));
    }
    polygon.Close();
    BRepBuilderAPI_MakeFace face(polygon.Wire(), true);
    if (!face.IsDone()) {
        throw Standard_Failure("the cutting line crosses itself");
    }
    BRepPrimAPI_MakePrism prism(face.Face(), gp_Vec(2.0 * deep * toward.x, 2.0 * deep * toward.y, 2.0 * deep * toward.z));
    // The sides follow the edges, and those come in the order of the corners.
    std::vector<TopoDS_Shape> sides;
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
    TopExp::MapShapes(face.Face(), TopAbs_EDGE, edges);
    for (std::size_t i = 0; i + 1 < cut.line.size(); ++i) {
        const Vec2 half = Middle(area[i], area[i + 1]);
        for (int k = 1; k <= edges.Extent(); ++k) {
            Bnd_Box box;
            BRepBndLib::Add(edges.FindKey(k), box);
            const gp_Pnt a = box.CornerMin();
            const gp_Pnt b = box.CornerMax();
            const Vec2 at = Project(cut.parent, {0.5 * (a.X() + b.X()), 0.5 * (a.Y() + b.Y()), 0.5 * (a.Z() + b.Z())});
            if (Distance(at, half) < 1.0e-3) {
                sides.push_back(prism.Generated(edges.FindKey(k)).First());
                break;
            }
        }
        if (sides.size() != i + 1) {
            throw Standard_Failure("the cutting line is not usable");
        }
    }
    BRepAlgoAPI_Cut done(shape, prism.Shape());
    if (!done.IsDone() || done.HasErrors()) {
        throw Standard_Failure("the model could not be cut here");
    }
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> left;
    TopExp::MapShapes(done.Shape(), TopAbs_FACE, left);
    for (std::size_t i = 0; i < sides.size(); ++i) {
        const auto& pieces = done.Modified(sides[i]);
        for (const auto& piece : pieces) {
            if (left.Contains(piece)) {
                out.faces[i].push_back(piece);
            }
        }
        if (pieces.IsEmpty() && left.Contains(sides[i])) {
            out.faces[i].push_back(sides[i]);
        }
    }
    out.shape = done.Shape();
    if (left.IsEmpty()) {
        out.shape.Nullify();
    }
    return out;
}

void HideBends(const BentCut& cut, const Frame& section, const StretchOutlines& outlines, double slack, ViewGeometry& out) {
    const double within = kSame + slack;
    const Vec2 along = Unit(Project(section, TowardViewer(cut.parent)));
    const std::size_t count = cut.line.size() - 1;
    const auto isAlong = [&](std::size_t i) { return IsAlong(Sub(cut.line[i + 1], cut.line[i]), cut.viewer); };
    for (std::size_t i = 0; i < count; ++i) {
        const Vec2 end = Project(section, InModel(cut.parent, cut.line[i + (i + 1 < count ? 1 : 0)]));
        if (!isAlong(i)) {
            if (i + 1 < count && !isAlong(i + 1)) {
                TakeAway(out.curves, end, along, Common(On(outlines[i], end, along, within), On(outlines[i + 1], end, along, within)), within);
            }
            continue;
        }
        if (i > 0 && i + 1 < count) {
            TakeAway(out.curves, end, along, Common(On(outlines[i - 1], end, along, within), On(outlines[i + 1], end, along, within)), within);
            continue;
        }
        Spans middle = On(outlines[i], end, along, within);
        if (middle.empty()) {
            continue;
        }
        double low = middle.front().first;
        double high = middle.front().second;
        for (const auto& [from, to] : middle) {
            low = std::min(low, from);
            high = std::max(high, to);
        }
        TakeAway(out.curves, end, along, {{low, high}}, within);
        const Vec2 from = Add(end, Mul(along, low));
        const Vec2 to = Add(end, Mul(along, high));
        std::erase_if(out.centerLines, [&](const CenterLine& line) {
            return Distance(line.from, Closest(line.from, from, to)) < within && Distance(line.to, Closest(line.to, from, to)) < within;
        });
        out.centerLines.push_back({from, to, false});
    }
}

} // namespace spark3d::drawing::detail
