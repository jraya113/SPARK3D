#include "spark3d/assembly/outline.hpp"

#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <GeomAbs_CurveType.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::assembly {

namespace {

using kernel::Vec2;
using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

constexpr double kTurnOfPiece = 0.01; // In radians, between two short pieces of a curve
constexpr double kGap = 1.0e-4;       // In mm, between a short piece and the curve

Vec2 operator-(const Vec2& a, const Vec2& b) { return {a.u - b.u, a.v - b.v}; }
double Dot(const Vec2& a, const Vec2& b) { return a.u * b.u + a.v * b.v; }
double Length(const Vec2& v) { return std::hypot(v.u, v.v); }

struct Found {
    TopoDS_Face face; // The flat one
    TopoDS_Wire wire;
};

/// One edge of the outline, in its plane and along the wire.
struct Piece {
    std::vector<Vec2> points;
    bool isRound = false;
    Vec2 center{};
    double radius = 0.0;
};

bool HasCurves(const TopoDS_Wire& wire) {
    for (TopExp_Explorer it(wire, TopAbs_EDGE); it.More(); it.Next()) {
        if (BRepAdaptor_Curve(TopoDS::Edge(it.Current())).GetType() != GeomAbs_Line) {
            return true;
        }
    }
    return false;
}

/// The flat face at one of these edges, and its wire with that edge. One with curves comes first,
/// because the walls of a plate have flat faces beside them on every side.
Found FlatBeside(const TopoDS_Shape& shape, const ShapeMap& edges, const TopoDS_Shape& except) {
    Found best;
    for (TopExp_Explorer faces(shape, TopAbs_FACE); faces.More(); faces.Next()) {
        const TopoDS_Face face = TopoDS::Face(faces.Current());
        if (face.IsSame(except) || BRepAdaptor_Surface(face).GetType() != GeomAbs_Plane) {
            continue;
        }
        for (TopExp_Explorer wires(face, TopAbs_WIRE); wires.More(); wires.Next()) {
            const TopoDS_Wire wire = TopoDS::Wire(wires.Current());
            for (TopExp_Explorer own(wire, TopAbs_EDGE); own.More(); own.Next()) {
                if (!edges.Contains(own.Current())) {
                    continue;
                }
                if (HasCurves(wire)) {
                    return {face, wire};
                }
                if (best.wire.IsNull()) {
                    best = {face, wire};
                }
            }
        }
    }
    return best;
}

Datum FrameOf(const TopoDS_Face& face) {
    const gp_Ax3 frame = BRepAdaptor_Surface(face).Plane().Position();
    const gp_Pnt o = frame.Location();
    const gp_Dir z = frame.Direction();
    const gp_Dir x = frame.XDirection();
    return {Datum::Form::Axis, {o.X(), o.Y(), o.Z()}, {z.X(), z.Y(), z.Z()}, {x.X(), x.Y(), x.Z()}, 0.0};
}

std::vector<Piece> PiecesOf(const Found& found, const Datum& frame) {
    const gp_Pnt origin(frame.point.x, frame.point.y, frame.point.z);
    const gp_Dir x(frame.xDir.x, frame.xDir.y, frame.xDir.z);
    const gp_Dir z(frame.direction.x, frame.direction.y, frame.direction.z);
    const gp_Dir y = z.Crossed(x);
    const auto flat = [&](const gp_Pnt& p) {
        const gp_Vec v(origin, p);
        return Vec2{v.Dot(gp_Vec(x)), v.Dot(gp_Vec(y))};
    };
    std::vector<Piece> pieces;
    for (BRepTools_WireExplorer it(found.wire, found.face); it.More(); it.Next()) {
        const TopoDS_Edge edge = it.Current();
        const BRepAdaptor_Curve curve(edge);
        const GCPnts_TangentialDeflection split(curve, kTurnOfPiece, kGap);
        Piece piece;
        for (int i = 1; i <= split.NbPoints(); ++i) {
            piece.points.push_back(flat(split.Value(i)));
        }
        if (edge.Orientation() == TopAbs_REVERSED) {
            std::reverse(piece.points.begin(), piece.points.end());
        }
        if (curve.GetType() == GeomAbs_Circle) {
            piece.isRound = true;
            piece.center = flat(curve.Circle().Location());
            piece.radius = curve.Circle().Radius();
        }
        pieces.push_back(std::move(piece));
    }
    return pieces;
}

/// Joins arcs of the same circle that follow each other. Modeling often leaves a round end in two.
std::vector<Piece> Joined(std::vector<Piece> pieces) {
    const auto continues = [](const Piece& a, const Piece& b) {
        return a.isRound && b.isRound && std::abs(a.radius - b.radius) < kGap && Length(a.center - b.center) < kGap;
    };
    // Begin where an arc does not go on from the last piece to the first one.
    for (std::size_t i = 0; i < pieces.size() && continues(pieces.back(), pieces.front()); ++i) {
        std::rotate(pieces.begin(), pieces.begin() + 1, pieces.end());
    }
    std::vector<Piece> out;
    for (auto& piece : pieces) {
        if (!out.empty() && continues(out.back(), piece)) {
            out.back().points.insert(out.back().points.end(), piece.points.begin() + 1, piece.points.end());
        } else {
            out.push_back(std::move(piece));
        }
    }
    return out;
}

template <typename Action>
OutlineResult Guarded(const kernel::Shape& shape, bool edge, int index, const Action& action) {
    try {
        ShapeMap map;
        if (!shape.IsNull()) {
            TopExp::MapShapes(kernel::OcctShape(shape), edge ? TopAbs_EDGE : TopAbs_FACE, map);
        }
        if (index < 0 || index >= map.Extent()) {
            return OutlineResult::Failure(edge ? "The edge is not there any more" : "The face is not there any more");
        }
        const TopoDS_Shape item = map.FindKey(index + 1);
        ShapeMap edges;
        TopExp::MapShapes(item, TopAbs_EDGE, edges);
        const Found found = FlatBeside(kernel::OcctShape(shape), edges, item);
        if (found.wire.IsNull()) {
            return OutlineResult::Failure("The outline needs a flat face beside it. Select a side face of the cam or a wall of the slot");
        }
        const Datum frame = FrameOf(found.face);
        return action(found, frame, PiecesOf(found, frame));
    } catch (const Standard_Failure& ex) {
        return OutlineResult::Failure(std::string("The outline cannot be used: ") + (ex.what() ? ex.what() : "geometry kernel error"));
    }
}

bool IsInside(const std::vector<Vec2>& polygon, const Vec2& p) {
    bool inside = false;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const auto& a = polygon[i];
        const auto& b = polygon[j];
        if ((a.v > p.v) != (b.v > p.v) && p.u < (b.u - a.u) * (p.v - a.v) / (b.v - a.v) + a.u) {
            inside = !inside;
        }
    }
    return inside;
}

/// Half a circle or nearly, as at the end of a slot. A wall that runs in an arc turns less far, or
/// has another radius.
bool IsEnd(const Piece& piece) {
    if (!piece.isRound || piece.points.size() < 3) {
        return false;
    }
    double turned = 0.0;
    for (std::size_t i = 1; i < piece.points.size(); ++i) {
        const Vec2 a = piece.points[i - 1] - piece.center;
        const Vec2 b = piece.points[i] - piece.center;
        turned += std::abs(std::atan2(a.u * b.v - a.v * b.u, Dot(a, b)));
    }
    return std::abs(turned - std::numbers::pi) < 0.02;
}

} // namespace

OutlineResult OutlineAt(const kernel::Shape& shape, bool edge, int index) {
    return Guarded(shape, edge, index, [](const Found& found, const Datum& frame, const std::vector<Piece>& pieces) {
        auto outline = std::make_shared<Outline>();
        outline->frame = frame;
        for (const auto& piece : pieces) {
            outline->points.insert(outline->points.end(), piece.points.begin(), piece.points.end() - 1);
        }
        outline->materialInside = BRepTools::OuterWire(found.face).IsSame(found.wire);
        if (outline->points.size() < 3) {
            return OutlineResult::Failure("The outline is too small");
        }
        return OutlineResult::Success(std::move(outline));
    });
}

OutlineResult SlotAt(const kernel::Shape& shape, bool edge, int index) {
    return Guarded(shape, edge, index, [](const Found&, const Datum& frame, const std::vector<Piece>& all) {
        const auto pieces = Joined(all);
        const auto wrong = []() {
            return OutlineResult::Failure("This is not a slot with two round ends. Select one of its walls");
        };
        // Round end, one wall, round end, other wall
        std::vector<std::size_t> ends;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            if (IsEnd(pieces[i])) {
                ends.push_back(i);
            }
        }
        if (ends.size() > 2) { // Walls that turn by half a circle: the ends are the small ones.
            std::sort(ends.begin(), ends.end(), [&](auto a, auto b) { return pieces[a].radius < pieces[b].radius; });
            ends.resize(2);
            std::sort(ends.begin(), ends.end());
        }
        if (ends.size() != 2 || ends[1] == ends[0] + 1 || std::abs(pieces[ends[0]].radius - pieces[ends[1]].radius) > 1.0e-4) {
            return wrong();
        }
        const double half = pieces[ends[0]].radius;
        const Vec2 from = pieces[ends[0]].center;
        const Vec2 to = pieces[ends[1]].center;
        std::vector<Vec2> wall;
        for (std::size_t i = ends[0] + 1; i < ends[1]; ++i) {
            wall.insert(wall.end(), pieces[i].points.begin(), pieces[i].points.end() - 1);
        }
        wall.push_back(pieces[ends[1] - 1].points.back());

        // The wall, moved by half the width to the side where the centers of the ends are
        auto outline = std::make_shared<Outline>();
        outline->frame = frame;
        outline->closed = false;
        const Vec2 start = wall[1] - wall[0];
        const double side = start.u * (from.v - wall[0].v) - start.v * (from.u - wall[0].u) > 0.0 ? 1.0 : -1.0;
        for (std::size_t i = 0; i < wall.size(); ++i) {
            const auto normal = [&](std::size_t a) {
                const Vec2 d = wall[a + 1] - wall[a];
                const double length = std::max(Length(d), 1.0e-12);
                return Vec2{-d.v / length * side, d.u / length * side};
            };
            const Vec2 before = normal(i == 0 ? 0 : i - 1);
            const Vec2 after = normal(i + 1 == wall.size() ? i - 1 : i);
            const Vec2 sum{before.u + after.u, before.v + after.v};
            const double scale = half * 2.0 / std::max(Dot(sum, sum), 1.0e-12);
            outline->points.push_back({wall[i].u + sum.u * scale, wall[i].v + sum.v * scale});
        }
        const double tolerance = 0.01 * half + 1.0e-3;
        if (Length(outline->points.front() - from) > tolerance || Length(outline->points.back() - to) > tolerance) {
            return wrong();
        }
        outline->points.front() = from;
        outline->points.back() = to;
        return OutlineResult::Success(std::move(outline));
    });
}

Vec2 NearestOn(const Outline& outline, const Vec2& p) {
    Vec2 best{};
    double least = std::numeric_limits<double>::max();
    const auto& points = outline.points;
    for (std::size_t i = outline.closed ? 0 : 1; i < points.size(); ++i) {
        const Vec2& a = points[i == 0 ? points.size() - 1 : i - 1];
        const Vec2 along = points[i] - a;
        const double length = Dot(along, along);
        const double t = length > 0.0 ? std::clamp(Dot(p - a, along) / length, 0.0, 1.0) : 0.0;
        const Vec2 on{a.u + along.u * t, a.v + along.v * t};
        if (const double d = Dot(p - on, p - on); d < least) {
            least = d;
            best = on;
        }
    }
    return best;
}

double DistanceFrom(const Outline& outline, const Vec2& p) {
    const double distance = Length(p - NearestOn(outline, p));
    return IsInside(outline.points, p) == outline.materialInside ? -distance : distance;
}

} // namespace spark3d::assembly
