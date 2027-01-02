#include "view_parts.hpp"

#include "bent_section.hpp"
#include "vec.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::drawing::detail {

namespace {

/// The IDs of up to four edges of a face, in order. They name the face, as long as it keeps these edges.
std::string NameOf(const TopoDS_Shape& face, const NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>& edges, const std::vector<std::string>& ids) {
    std::set<std::string> found;
    for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
        const int index = edges.FindIndex(it.Current());
        if (index > 0 && static_cast<std::size_t>(index) <= ids.size() && !ids[static_cast<std::size_t>(index - 1)].empty()) {
            found.insert(ids[static_cast<std::size_t>(index - 1)]);
        }
    }
    std::string name;
    int count = 0;
    for (const auto& id : found) {
        if (++count > 4) {
            break;
        }
        name += (name.empty() ? "" : "|") + id;
    }
    return name;
}

} // namespace

/// The sides of the round faces, where a view or a section draws a line without an edge.
void AddSides(const Body& body, const Frame& frame, const std::function<bool(const Vec3&)>& isLeft, const DrawnLines& lines, std::vector<SourceEdge>& out) {
    const Vec3 toward = TowardViewer(frame);
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(body.shape, TopAbs_EDGE, edges);
    TopExp::MapShapes(body.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
        const auto type = surface.GetType();
        if (type != GeomAbs_Cylinder && type != GeomAbs_Cone && type != GeomAbs_Torus) {
            continue;
        }
        const gp_Ax3 place = type == GeomAbs_Cylinder ? surface.Cylinder().Position() : type == GeomAbs_Cone ? surface.Cone().Position()
                                                                                                             : surface.Torus().Position();
        if (std::abs(Dot(From(place.Direction()), toward)) > 1.0e-6) {
            continue;
        }
        const std::string name = NameOf(faces.FindKey(i), edges, body.edgeIds);
        if (name.empty()) {
            continue;
        }
        const Vec3 across = Unit(Cross(From(place.Direction()), toward));
        const double angle = std::atan2(Dot(across, From(place.YDirection())), Dot(across, From(place.XDirection())));
        const double v0 = surface.FirstVParameter();
        const double v1 = surface.LastVParameter();
        for (const bool isFirst : {true, false}) {
            constexpr double kInside = 1.0e-6; // At the very end of a face there is an edge, also when it goes around.
            const bool goesAround = surface.LastUParameter() - surface.FirstUParameter() > 2.0 * kPi - kInside;
            const double u0 = surface.FirstUParameter();
            const double turn = std::remainder(angle + (isFirst ? 0.0 : kPi) - u0, 2.0 * kPi);
            const double u = u0 + (turn < 0.0 ? turn + 2.0 * kPi : turn);
            if (!goesAround && (u < u0 + kInside || u > surface.LastUParameter() - kInside)) {
                continue;
            }
            SourceEdge side;
            side.body = body.id;
            side.edge = std::string(kSideOfFace) + (isFirst ? "+" : "-") + name;
            const int steps = type == GeomAbs_Torus ? std::max(4, static_cast<int>(std::ceil((v1 - v0) / (kPi / 36.0)))) : 16;
            for (int n = 0; n <= steps; ++n) {
                const Vec3 at = From(surface.Value(u, v0 + (v1 - v0) * n / steps));
                const Vec2 drawn = Project(frame, at);
                side.points.push_back(drawn);
                if (n > 0 && n < steps && isLeft(at)) {
                    constexpr double kReach = 2.0e-3;
                    side.visible = side.visible || lines.On(drawn, false, kReach);
                    side.hidden = side.hidden || lines.On(drawn, true, kReach);
                }
            }
            side.start = side.points.front();
            side.end = side.points.back();
            side.middle = side.points[side.points.size() / 2];
            if ((!side.visible && !side.hidden) || Distance(side.start, side.middle) < kSame) {
                continue;
            }
            if (type == GeomAbs_Torus) {
                side.kind = SourceEdge::Kind::Circle;
                side.radius = surface.Torus().MinorRadius();
                side.center = Project(frame, Add(From(place.Location()), Mul(across, (isFirst ? 1.0 : -1.0) * surface.Torus().MajorRadius())));
                side.sweep = std::min(v1 - v0, 2.0 * kPi);
            } else {
                side.kind = SourceEdge::Kind::Line;
                side.points = {side.start, side.middle, side.end};
            }
            out.push_back(std::move(side));
        }
    }
}

namespace {

/// A circle of the model and the edge of the view that shows it, or a part of it.
struct RoundPiece {
    std::size_t edge = 0;
    gp_Circ circle;
};

/// Files from other programs often have a circle in two halves. Dimensions treat all pieces of it as the whole.
void JoinPieces(const std::vector<RoundPiece>& pieces, const Vec3& toward, std::vector<SourceEdge>& edges) {
    const auto isSame = [](const gp_Circ& a, const gp_Circ& b) {
        return std::abs(a.Radius() - b.Radius()) < kSame && a.Location().Distance(b.Location()) < kSame && a.Axis().Direction().IsParallel(b.Axis().Direction(), 1.0e-9);
    };
    std::vector<bool> isDone(pieces.size(), false);
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        std::vector<std::size_t> same;
        double sweep = 0.0;
        for (std::size_t k = i; k < pieces.size(); ++k) {
            if (!isDone[k] && isSame(pieces[i].circle, pieces[k].circle)) {
                isDone[k] = true;
                same.push_back(pieces[k].edge);
                sweep += edges[pieces[k].edge].sweep;
            }
        }
        if (same.size() < 2 || std::abs(sweep - 2.0 * kPi) > 1.0e-6) {
            continue;
        }
        const auto isAny = [&](bool SourceEdge::*what) { return std::any_of(same.begin(), same.end(), [&](std::size_t k) { return edges[k].*what; }); };
        const bool visible = isAny(&SourceEdge::visible);
        const bool hidden = isAny(&SourceEdge::hidden);
        const bool isSide = std::abs(Dot(From(pieces[i].circle.Axis().Direction()), toward)) < 1.0e-6;
        for (const std::size_t k : same) {
            SourceEdge& edge = edges[k];
            if (!isSide && edge.kind != SourceEdge::Kind::Circle) {
                continue; // On a slant
            }
            edge.sweep = 2.0 * kPi;
            if (isSide) {
                const Vec2 along = Unit(Sub(edges[same.front()].high, edges[same.front()].low));
                edge.kind = SourceEdge::Kind::SideCircle;
                edge.low = Add(edge.center, Mul(along, -edge.radius));
                edge.high = Add(edge.center, Mul(along, edge.radius));
                edge.points = {edge.low, edge.center, edge.high};
                edge.visible = visible;
                edge.hidden = hidden;
            }
        }
    }
}

} // namespace

/// The edges of the model that a dimension can use in this view.
void AddSourceEdges(const Body& body, const Frame& frame, const std::function<bool(const Vec3&)>& isLeft, const DrawnLines& lines,
                    std::vector<SourceEdge>& out) {
    const Vec3 toward = TowardViewer(frame);
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
    TopExp::MapShapes(body.shape, TopAbs_EDGE, edges);
    std::vector<RoundPiece> pieces;
    for (int i = 1; i <= edges.Extent() && static_cast<std::size_t>(i) <= body.edgeIds.size(); ++i) {
        const TopoDS_Edge& edge = TopoDS::Edge(edges.FindKey(i));
        if (BRep_Tool::Degenerated(edge) || body.edgeIds[static_cast<std::size_t>(i - 1)].empty()) {
            continue;
        }
        const BRepAdaptor_Curve curve(edge);
        const double first = curve.FirstParameter();
        const double last = curve.LastParameter();
        SourceEdge source;
        source.body = body.id;
        source.edge = body.edgeIds[static_cast<std::size_t>(i - 1)];
        const Vec3 start = From(curve.Value(first));
        const Vec3 end = From(curve.Value(last));
        source.start = Project(frame, start);
        source.end = Project(frame, end);
        source.middle = Project(frame, From(curve.Value(0.5 * (first + last))));
        bool kept = isLeft(start) && isLeft(end) && isLeft(From(curve.Value(0.5 * (first + last))));
        if (curve.GetType() == GeomAbs_Line) {
            if (Distance(source.start, source.end) < kSame) {
                continue; // It points at the viewer. Its ends belong to other edges too.
            }
            source.kind = SourceEdge::Kind::Line;
            source.points = {source.start, source.middle, source.end};
        } else {
            for (const auto& p : Sample(curve)) {
                source.points.push_back(Project(frame, From(p)));
            }
        }
        if (curve.GetType() == GeomAbs_Circle) {
            const gp_Circ circle = curve.Circle();
            const Vec3 center = From(circle.Location());
            const Vec3 axis = From(circle.Axis().Direction());
            const double facing = std::abs(Dot(axis, toward));
            source.center = Project(frame, center);
            source.radius = circle.Radius();
            source.sweep = std::min(last - first, 2.0 * kPi);
            if (facing > 1.0 - 1.0e-9) {
                source.kind = SourceEdge::Kind::Circle;
            } else if (facing < 1.0e-6 && source.sweep >= kPi - 1.0e-6) {
                // An arc of half a circle only shows its full width from some directions.
                const Vec2 along = Unit(Project(frame, Cross(axis, toward)));
                double low = 0.0;
                double high = 0.0;
                for (const auto& p : source.points) {
                    low = std::min(low, Dot(Sub(p, source.center), along));
                    high = std::max(high, Dot(Sub(p, source.center), along));
                }
                const double full = source.radius * (1.0 - 1.0e-3);
                if (low < -full && high > full) {
                    source.kind = SourceEdge::Kind::SideCircle;
                    source.low = Add(source.center, Mul(along, -source.radius));
                    source.high = Add(source.center, Mul(along, source.radius));
                    source.points = {source.low, source.center, source.high};
                    kept = isLeft(center);
                }
            }
            if (facing < 1.0e-6 && source.kind == SourceEdge::Kind::Other) { // Such as the end of a shaft at a keyway
                const Vec2 along = Unit(Project(frame, Cross(axis, toward)));
                const auto place = [&](const Vec2& p) { return Dot(Sub(p, source.center), along); };
                const auto [least, most] = std::minmax({place(source.start), place(source.end)});
                double low = least;
                double high = most;
                for (const auto& p : source.points) { // Beyond its ends, it turns back at the full radius.
                    low = place(p) < least - kSame ? -source.radius : low;
                    high = place(p) > most + kSame ? source.radius : high;
                }
                if (high - low > kSame) {
                    source.kind = SourceEdge::Kind::SideArc;
                    source.low = Add(source.center, Mul(along, low));
                    source.high = Add(source.center, Mul(along, high));
                }
            }
        }
        if (curve.GetType() == GeomAbs_Circle && source.sweep < 2.0 * kPi - 1.0e-6) {
            pieces.push_back({out.size(), curve.Circle()});
        }
        if (kept) {
            constexpr double kReach = 2.0e-3;
            for (std::size_t n = 0; n + 1 < source.points.size() && !(source.visible && source.hidden); ++n) {
                // The points of a curve lie on it, but the middle between two of them does not.
                const bool isStraight = source.points.size() <= 3;
                const Vec2 at = isStraight ? Middle(source.points[n], source.points[n + 1]) : source.points[std::max<std::size_t>(n, 1)];
                source.visible = source.visible || lines.On(at, false, kReach);
                source.hidden = source.hidden || lines.On(at, true, kReach);
            }
        }
        out.push_back(std::move(source));
    }
    JoinPieces(pieces, toward, out);
}

/// The same as AddSourceEdges. Each edge is where the stretch puts it that shows it.
void AddTurnedEdges(const Body& body, const Frame& frame, const BentCut& cut, const std::vector<FlatStretch>& flat, const DrawnLines& lines,
                    ViewGeometry& to) {
    std::vector<SourceEdge>& out = to.edges;
    std::map<std::string, std::size_t> known;
    for (const auto& stretch : flat) {
        const Body turned{body.id, body.shape.Moved(TopLoc_Location(stretch.motion)), body.edgeIds, body.color, {}};
        std::vector<SourceEdge> sides;
        AddSides(turned, frame, [&](const Vec3& at) { return Shows(cut, stretch, at); }, lines, sides);
        for (auto& side : sides) {
            if (std::none_of(to.sides.begin(), to.sides.end(), [&](const SourceEdge& other) { return other.body == side.body && other.edge == side.edge; })) {
                to.sides.push_back(std::move(side));
            }
        }
        std::vector<SourceEdge> found;
        AddSourceEdges(turned, frame, [&](const Vec3& at) { return Shows(cut, stretch, at); }, lines, found);
        for (auto& edge : found) {
            const auto [it, isNew] = known.try_emplace(edge.edge, out.size());
            if (isNew) {
                out.push_back(std::move(edge));
            } else if (auto& before = out[it->second]; !before.visible && (edge.visible || (edge.hidden && !before.hidden))) {
                before = std::move(edge);
            }
        }
    }
}

} // namespace spark3d::drawing::detail
