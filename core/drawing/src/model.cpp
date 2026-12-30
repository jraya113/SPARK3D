#include "spark3d/drawing/view_geometry.hpp"

#include "bent_section.hpp"
#include "cut_views.hpp"
#include "draft_view.hpp"
#include "hidden_lines.hpp"
#include "spark3d/drawing/feature_notes.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "shading.hpp"
#include "thread_lines.hpp"
#include "vec.hpp"
#include "view_print.hpp"
#include "worker.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepLib.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_HLRToShape.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <tuple>

namespace spark3d::drawing {

using namespace detail;

namespace {

/// Two places on the paper that are closer than this are the same one, in mm of the model.
constexpr double kSame = 1.0e-5;

Vec3 From(const gp_Pnt& p) { return {p.X(), p.Y(), p.Z()}; }
Vec3 From(const gp_Dir& d) { return {d.X(), d.Y(), d.Z()}; }
gp_Pnt Point(const Vec3& p) { return {p.x, p.y, p.z}; }
gp_Dir Direction(const Vec3& d) { return {d.x, d.y, d.z}; }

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

/// Finds out whether a place lies on a line that the view draws.
class DrawnLines {
public:
    /// `slack` is how far the lines can be from the edges that they stand for.
    explicit DrawnLines(const std::vector<DrawnCurve>& curves, double slack) : slack_(slack) {
        for (const auto& drawn : curves) {
            Box box{drawn.curve.points.front(), drawn.curve.points.front(), &drawn};
            for (const auto& p : drawn.curve.points) {
                box.low = {std::min(box.low.u, p.u), std::min(box.low.v, p.v)};
                box.high = {std::max(box.high.u, p.u), std::max(box.high.v, p.v)};
            }
            boxes_.push_back(box);
        }
    }

    [[nodiscard]] bool On(const Vec2& at, bool hidden, double within) const {
        const double reach = within + slack_;
        return std::any_of(boxes_.begin(), boxes_.end(), [&](const Box& box) {
            if ((box.drawn->line == LineClass::Hidden) != hidden || at.u < box.low.u - reach || at.v < box.low.v - reach ||
                at.u > box.high.u + reach || at.v > box.high.v + reach) {
                return false;
            }
            const auto& curve = box.drawn->curve;
            if (curve.kind == Curve::Kind::Arc && std::abs(Distance(at, curve.center) - curve.radius) > reach) {
                return false;
            }
            // The points of an arc lie on it, but the lines between them do not.
            const double slack = curve.kind == Curve::Kind::Line ? reach : reach + 2.0e-3 * std::max(curve.radius, 1.0);
            for (std::size_t i = 0; i + 1 < curve.points.size(); ++i) {
                if (Distance(at, Closest(at, curve.points[i], curve.points[i + 1])) <= slack) {
                    return true;
                }
            }
            return false;
        });
    }

private:
    struct Box {
        Vec2 low;
        Vec2 high;
        const DrawnCurve* drawn;
    };
    std::vector<Box> boxes_;
    double slack_;
};

/// The plane that a section view cuts along, and which side of it goes.
struct Cut {
    Vec3 at{};
    Vec3 toward{}; // To the viewer. Everything on this side is taken away.
    std::optional<BentCut> bent{}; // Instead of the plane
};

/// All that a view leaves out.
struct Cuts {
    std::optional<Cut> half;
    std::vector<BreakOut> breakOuts;
    std::vector<SlicePlane> slices;
    std::vector<std::shared_ptr<const std::vector<TopoDS_Shape>>> overlays; // The parts that move, where they go
    std::set<std::string> whole{};                                                // The bodies that nothing is cut from
};

struct Body {
    std::string id;
    TopoDS_Shape shape;
    std::vector<std::string> edgeIds;
    std::array<double, 3> color;
    std::vector<PlacedThread> threads{};
    bool staysWhole = false;
};

double Depth(const Cut& cut, const Vec3& point) {
    return Dot(cut.toward, Add(point, Mul(cut.at, -1.0)));
}

/// Takes the part of a body in front of the cutting plane away. Null when nothing is left.
TopoDS_Shape Halved(const TopoDS_Shape& body, const Cut& cut, const Frame& frame) {
    Bnd_Box bounds;
    BRepBndLib::Add(body, bounds);
    if (bounds.IsVoid()) {
        return body;
    }
    double x0 = 0.0, y0 = 0.0, z0 = 0.0, x1 = 0.0, y1 = 0.0, z1 = 0.0;
    bounds.Get(x0, y0, z0, x1, y1, z1);
    double nearest = std::numeric_limits<double>::max();
    double farthest = std::numeric_limits<double>::lowest();
    for (const double x : {x0, x1}) {
        for (const double y : {y0, y1}) {
            for (const double z : {z0, z1}) {
                const double depth = Depth(cut, {x, y, z});
                nearest = std::min(nearest, depth);
                farthest = std::max(farthest, depth);
            }
        }
    }
    if (farthest <= 1.0e-6) {
        return body;
    }
    if (nearest >= -1.0e-6) {
        return {};
    }
    const Vec3 middle{0.5 * (x0 + x1), 0.5 * (y0 + y1), 0.5 * (z0 + z1)};
    const double reach = 1.0 + std::hypot(x1 - x0, y1 - y0, z1 - z0);
    const Vec3 foot = Add(middle, Mul(cut.toward, -Depth(cut, middle)));
    const Vec3 corner = Add(foot, Add(Mul(frame.right, -reach), Mul(frame.up, -reach)));
    const TopoDS_Shape tool =
        BRepPrimAPI_MakeBox(gp_Ax2(Point(corner), Direction(cut.toward), Direction(frame.right)), 2.0 * reach,
                            2.0 * reach, 2.0 * reach)
            .Shape();
    BRepAlgoAPI_Cut halved(body, tool);
    if (!halved.IsDone() || halved.HasErrors()) {
        throw Standard_Failure("the model could not be cut here");
    }
    return halved.Shape();
}

CutFace Outlined(const TopoDS_Shape& face, const Frame& frame, int body) {
    CutFace found;
    found.body = body;
    for (TopExp_Explorer edges(face, TopAbs_EDGE); edges.More(); edges.Next()) {
        const TopoDS_Edge& edge = TopoDS::Edge(edges.Current());
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        const auto points = Sample(BRepAdaptor_Curve(edge));
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            found.outline.emplace_back(Project(frame, From(points[i])), Project(frame, From(points[i + 1])));
        }
    }
    return found;
}

std::vector<CutFace> CutFaces(const TopoDS_Shape& halved, const Cut& cut, const Frame& frame, int body) {
    std::vector<CutFace> out;
    for (TopExp_Explorer it(halved, TopAbs_FACE); it.More(); it.Next()) {
        const TopoDS_Face& face = TopoDS::Face(it.Current());
        const BRepAdaptor_Surface surface(face);
        if (surface.GetType() != GeomAbs_Plane) {
            continue;
        }
        const gp_Pln plane = surface.Plane();
        if (std::abs(Dot(From(plane.Axis().Direction()), cut.toward)) < 1.0 - 1.0e-9 ||
            std::abs(Depth(cut, From(plane.Location()))) > 1.0e-6) {
            continue;
        }
        out.push_back(Outlined(face, frame, body));
    }
    return out;
}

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

/// The rim of a hole in a round face is no circle, but looks like one from where the hole comes.
void RoundRims(ViewGeometry& out) {
    for (auto& edge : out.edges) {
        if (edge.kind != SourceEdge::Kind::Other || edge.points.size() < 5) {
            continue;
        }
        const auto hole = std::find_if(out.holes.begin(), out.holes.end(), [&](const Hole& each) {
            return std::all_of(edge.points.begin(), edge.points.end(), [&](const Vec2& p) { return std::abs(Distance(p, each.at) - 0.5 * each.diameter) < 2.0e-3; });
        });
        if (hole == out.holes.end()) {
            continue;
        }
        double turn = 0.0;
        for (std::size_t i = 0; i + 1 < edge.points.size(); ++i) {
            const Vec2 a = Sub(edge.points[i], hole->at);
            const Vec2 b = Sub(edge.points[i + 1], hole->at);
            turn += std::atan2(Cross(a, b), Dot(a, b));
        }
        edge.kind = SourceEdge::Kind::Circle;
        edge.center = hole->at;
        edge.radius = 0.5 * hole->diameter;
        edge.sweep = std::abs(turn) > 2.0 * kPi - 1.0e-3 ? 2.0 * kPi : std::abs(turn);
    }
}

/// Lets dimensions hold on to the circles on which holes lie.
void AddHoleCircles(ViewGeometry& out) {
    for (const auto& circle : HoleCirclesOf(out.marks)) {
        const SourceEdge* first = nullptr; // The hole that names it
        for (const auto& edge : out.edges) {
            const bool isHole = edge.kind == SourceEdge::Kind::Circle &&
                                std::any_of(circle.holes.begin(), circle.holes.end(), [&](const CenterMark& hole) { return Distance(hole.at, edge.center) < 1.0e-3; });
            if (isHole && (!first || std::tie(edge.body, edge.edge) < std::tie(first->body, first->edge))) {
                first = &edge;
            }
        }
        if (!first) {
            continue;
        }
        SourceEdge ring;
        ring.body = first->body;
        ring.edge = kCircleOfHoles + first->edge;
        for (int n = 2; out.Find(ring.body, ring.edge); ++n) { // Holes can lie on two circles.
            ring.edge = kCircleOfHoles + std::to_string(n) + " " + first->edge;
        }
        ring.kind = SourceEdge::Kind::Circle;
        ring.center = circle.at;
        ring.radius = circle.radius;
        ring.sweep = 2.0 * kPi;
        ring.points = Arc(circle.at, circle.radius, 0.0, 2.0 * kPi).points;
        ring.start = ring.end = ring.points.front();
        ring.middle = ring.points[ring.points.size() / 2];
        out.holeCircles.push_back(std::move(ring));
    }
}

/// The edges of the model that a dimension can use in this view.
void AddSourceEdges(const Body& body, const Frame& frame, const std::function<bool(const Vec3&)>& isLeft, const DrawnLines& lines,
                    std::vector<SourceEdge>& out) {
    const Vec3 toward = TowardViewer(frame);
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
    TopExp::MapShapes(body.shape, TopAbs_EDGE, edges);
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
}

void AddCenterMarks(ViewGeometry& out) {
    using Marks = std::map<std::pair<long long, long long>, CenterMark>;
    Marks marks;
    Marks arcs;
    for (const auto& edge : out.edges) {
        if (edge.kind != SourceEdge::Kind::Circle || (!edge.visible && !edge.hidden)) {
            continue;
        }
        auto& mark = (edge.sweep < kPi - 1.0e-6 ? arcs : marks).try_emplace({std::llround(edge.center.u * 1.0e3), std::llround(edge.center.v * 1.0e3)},
                                       CenterMark{edge.center, 0.0, true})
                         .first->second;
        if (edge.visible && mark.hidden) {
            mark = {edge.center, edge.radius, false};
        } else if (edge.visible == !mark.hidden) {
            mark.radius = std::max(mark.radius, edge.radius);
        }
    }
    for (const auto& [at, mark] : marks) {
        out.marks.push_back(mark);
    }
    for (const auto& [at, mark] : arcs) {
        if (!marks.contains(at)) {
            out.arcMarks.push_back(mark);
        }
    }
}

/// Center lines of the round faces that are seen from the side.
void AddCenterLines(const TopoDS_Shape& shape, const Frame& frame, const DrawnLines& lines, ViewGeometry& out,
                    const std::function<bool(const CenterLine&)>& isWanted = {}) {
    const Vec3 toward = TowardViewer(frame);
    struct Span {
        Vec2 origin;
        Vec2 along;
        double low;
        double high;
        bool hidden;
        double radius;
    };
    std::vector<Span> spans;
    struct Wall {
        GeomAbs_SurfaceType type;
        double radius;
        double low;
        double high;
        double turn;
        gp_Ax1 axis;
    };
    std::vector<Wall> walls;
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
        const auto type = surface.GetType();
        if (type == GeomAbs_Cylinder || type == GeomAbs_Cone) {
            const bool isRound = type == GeomAbs_Cylinder;
            walls.push_back({type, isRound ? surface.Cylinder().Radius() : surface.Cone().RefRadius(), surface.FirstVParameter(), surface.LastVParameter(),
                             surface.LastUParameter() - surface.FirstUParameter(), isRound ? surface.Cylinder().Axis() : surface.Cone().Axis()});
        }
    }
    std::size_t next = 0;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
        const bool isCone = surface.GetType() == GeomAbs_Cone;
        if (surface.GetType() != GeomAbs_Cylinder && !isCone) {
            continue;
        }
        const Wall& wall = walls[next++];
        const gp_Ax1& axis = wall.axis;
        const Vec3 direction = From(axis.Direction());
        if (std::abs(Dot(direction, toward)) > 1.0e-6) {
            continue;
        }
        // A fillet covers a quarter turn, a hole at least half of one. A cut can leave two pieces of that half, and
        // a little less than half when its line was not drawn exactly through the middle.
        constexpr double kNearlyHalf = kPi - 0.1;
        double turn = wall.turn;
        for (std::size_t k = 0; k < walls.size() && turn < kNearlyHalf; ++k) {
            const Wall& other = walls[k];
            const bool isSame = &other != &wall && other.type == wall.type && std::abs(other.radius - wall.radius) < kSame && std::abs(other.low - wall.low) < kSame &&
                                std::abs(other.high - wall.high) < kSame && other.axis.Location().Distance(wall.axis.Location()) < kSame &&
                                other.axis.Direction().IsEqual(wall.axis.Direction(), 1.0e-9);
            turn += isSame ? other.turn : 0.0;
        }
        if (turn < kNearlyHalf) {
            continue;
        }
        const double slope = isCone ? std::cos(surface.Cone().SemiAngle()) : 1.0;
        const Vec2 origin = Project(frame, From(axis.Location()));
        const Vec2 along = Unit(Project(frame, direction));
        const double from = surface.FirstVParameter() * slope;
        const double to = surface.LastVParameter() * slope;
        const double grow = isCone ? std::sin(surface.Cone().SemiAngle()) : 0.0;
        bool visible = false;
        bool hidden = false;
        double largest = 0.0;
        for (const double part : {0.1, 0.3, 0.5, 0.7, 0.9}) {
            const double v = surface.FirstVParameter() + part * (surface.LastVParameter() - surface.FirstVParameter());
            const double radius = isCone ? std::abs(surface.Cone().RefRadius() + v * grow) : surface.Cylinder().Radius();
            largest = std::max(largest, radius);
            for (const double side : {-1.0, 1.0}) {
                const Vec2 at = Add(Add(origin, Mul(along, v * slope)), Mul(Left(along), side * radius));
                const double slack = 2.0e-3 * std::max(1.0, radius); // The edge of such a cut is that much nearer.
                visible = visible || lines.On(at, false, slack);
                hidden = hidden || lines.On(at, true, slack);
            }
        }
        if (!visible && !hidden) {
            continue;
        }
        Span span{origin, along, std::min(from, to), std::max(from, to), !visible, largest};
        // Joins what lies on one axis, such as a hole and its counterbore.
        const auto same = std::find_if(spans.begin(), spans.end(), [&](const Span& other) {
            return other.hidden == span.hidden && std::abs(Cross(other.along, span.along)) < 1.0e-6 &&
                   std::abs(Cross(Sub(span.origin, other.origin), other.along)) < kSame;
        });
        if (same == spans.end()) {
            spans.push_back(span);
            continue;
        }
        same->radius = std::max(same->radius, span.radius);
        for (const double end : {span.low, span.high}) {
            const double there = Dot(Sub(Add(span.origin, Mul(span.along, end)), same->origin), same->along);
            same->low = std::min(same->low, there);
            same->high = std::max(same->high, there);
        }
    }
    for (const auto& span : spans) {
        const CenterLine line{Add(span.origin, Mul(span.along, span.low)), Add(span.origin, Mul(span.along, span.high)),
                              span.hidden, span.radius};
        const bool drawn = std::any_of(out.centerLines.begin(), out.centerLines.end(), [&](const CenterLine& other) {
            return (Distance(other.from, line.from) < kSame && Distance(other.to, line.to) < kSame) ||
                   (Distance(other.from, line.to) < kSame && Distance(other.to, line.from) < kSame);
        });
        if (!drawn && (!isWanted || isWanted(line))) {
            out.centerLines.push_back(line);
        }
    }
}

/// The distance from `from` to the first face of the shape in a direction, or nothing.
std::optional<double> FirstHit(IntCurvesFace_ShapeIntersector& faces, const Vec3& from, const Vec3& way) {
    std::optional<double> first;
    faces.Perform(gp_Lin(Point(from), Direction(way)), kSame, RealLast());
    for (int i = 1; faces.IsDone() && i <= faces.NbPnt(); ++i) {
        if (!first || faces.WParameter(i) < *first) {
            first = faces.WParameter(i);
        }
    }
    return first;
}

/// Round holes that are open towards the viewer, with their counterbores and countersinks.
void AddHoles(const TopoDS_Shape& shape, const Frame& frame, ViewGeometry& out) {
    const Vec3 toward = TowardViewer(frame);
    struct Wall {
        double low; // Along the direction to the viewer
        double high;
        double radius; // The largest one of a cone
        double turn;
        bool cone;
    };
    std::map<std::pair<long long, long long>, std::vector<Wall>> axes;
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face& face = TopoDS::Face(faces.FindKey(i));
        const BRepAdaptor_Surface surface(face);
        const bool isCone = surface.GetType() == GeomAbs_Cone;
        if (surface.GetType() != GeomAbs_Cylinder && !isCone) {
            continue;
        }
        const gp_Ax1 axis = isCone ? surface.Cone().Axis() : surface.Cylinder().Axis();
        const bool isDirect = isCone ? surface.Cone().Position().Direct() : surface.Cylinder().Position().Direct();
        const double facing = Dot(From(axis.Direction()), toward);
        // The wall of a hole faces its axis.
        if (std::abs(facing) < 1.0 - 1.0e-9 || (face.Orientation() == TopAbs_REVERSED) != isDirect) {
            continue;
        }
        const double slope = isCone ? std::cos(surface.Cone().SemiAngle()) : 1.0;
        const double grow = isCone ? std::sin(surface.Cone().SemiAngle()) : 0.0;
        const double base = Dot(From(axis.Location()), toward);
        const double from = surface.FirstVParameter();
        const double to = surface.LastVParameter();
        const double a = base + facing * from * slope;
        const double b = base + facing * to * slope;
        const auto radiusAt = [&](double v) { return isCone ? std::abs(surface.Cone().RefRadius() + v * grow) : surface.Cylinder().Radius(); };
        if (isCone && (radiusAt(from) > radiusAt(to)) != (a > b)) {
            continue; // The tip of a drill gets narrower towards its bottom, and this one does not.
        }
        const Vec2 at = Project(frame, From(axis.Location()));
        auto& walls = axes[{std::llround(at.u * 1.0e3), std::llround(at.v * 1.0e3)}];
        const Wall wall{std::min(a, b), std::max(a, b), std::max(radiusAt(from), radiusAt(to)), surface.LastUParameter() - surface.FirstUParameter(), isCone};
        // Some shapes have a round wall in two halves.
        const auto half = std::find_if(walls.begin(), walls.end(), [&](const Wall& other) {
            return other.cone == wall.cone && std::abs(other.low - wall.low) < kSame && std::abs(other.high - wall.high) < kSame && std::abs(other.radius - wall.radius) < kSame;
        });
        if (half != walls.end()) {
            half->turn += wall.turn;
        } else {
            walls.push_back(wall);
        }
    }
    if (axes.empty()) {
        return;
    }
    IntCurvesFace_ShapeIntersector hits;
    hits.Load(shape, 1.0e-6);
    for (auto& [key, walls] : axes) {
        std::erase_if(walls, [](const Wall& wall) { return wall.turn < 2.0 * kPi - 1.0e-6; });
        const Wall* main = nullptr;
        for (const auto& wall : walls) {
            if (!wall.cone && (!main || wall.radius < main->radius)) {
                main = &wall;
            }
        }
        if (!main) {
            continue;
        }
        Hole hole;
        hole.at = {static_cast<double>(key.first) * 1.0e-3, static_cast<double>(key.second) * 1.0e-3};
        hole.diameter = 2.0 * main->radius;
        const double middle = 0.5 * (main->low + main->high);
        // Beside the axis, because a line through the tip of a cone may miss it.
        const Vec3 inside = Add(Add(Mul(frame.right, hole.at.u + 0.3 * main->radius), Mul(frame.up, hole.at.v + 0.2 * main->radius)), Mul(toward, middle));
        if (FirstHit(hits, inside, toward)) {
            continue; // Something lies in front of it.
        }
        double top = main->high;
        for (const auto& wall : walls) {
            if (wall.low < main->high - kSame) {
                continue;
            }
            top = std::max(top, wall.high);
            if (wall.cone) {
                hole.sinkDiameter = std::max(hole.sinkDiameter, 2.0 * wall.radius);
            } else if (2.0 * wall.radius > hole.boreDiameter) {
                hole.boreDiameter = 2.0 * wall.radius;
                hole.boreDepth = wall.high - wall.low;
            }
        }
        const auto bottom = FirstHit(hits, inside, Mul(toward, -1.0));
        if (bottom && *bottom < middle - main->low + main->radius) {
            hole.depth = top - main->low;
        }
        out.holes.push_back(hole);
    }
}

/// Names the threads of a body, also in its holes, which begin at `first`. Counts the holes that are the same.
void AddThreads(const Body& body, const Frame& frame, ViewGeometry& out, std::ptrdiff_t first) {
    constexpr double kNear = 2.0e-3; // The place of a hole is rounded.
    const Vec3 toward = TowardViewer(frame);
    for (const auto& thread : body.threads) {
        const Vec2 at = Project(frame, thread.at);
        const bool isFacing = std::abs(Dot(thread.along, toward)) > 1.0 - 1.0e-9;
        for (auto hole = out.holes.begin() + first; hole != out.holes.end() && isFacing && thread.isHole; ++hole) {
            if (Distance(hole->at, at) < kNear && std::abs(hole->diameter - thread.diameter) < kNear) {
                hole->thread = thread.name;
                hole->threadDepth = thread.depth > 0.0 ? thread.depth : thread.length;
            }
        }
        out.threads.push_back({body.id, at, isFacing ? std::nullopt : std::optional(Unit(Project(frame, thread.along))), thread.diameter, thread.length, thread.name});
    }
    const auto key = [](const Hole& hole) {
        const auto rounded = [](double value) { return std::llround(value * 1.0e3); };
        return std::tuple(rounded(hole.diameter), rounded(hole.depth), rounded(hole.boreDiameter), rounded(hole.boreDepth), rounded(hole.sinkDiameter), hole.thread,
                          rounded(hole.threadDepth));
    };
    for (auto hole = out.holes.begin() + first; hole != out.holes.end(); ++hole) {
        hole->count = static_cast<int>(std::count_if(out.holes.begin() + first, out.holes.end(), [&](const Hole& other) { return key(other) == key(*hole); }));
    }
}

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

/// The way of a part from where it belongs to where it is drawn, in the model.
struct Trail {
    Vec3 from{};
    Vec3 to{};
};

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

/// Only the cut faces, without anything in front of them or behind them.
void ComputeSlices(const std::vector<Body>& bodies, const Frame& frame, const std::vector<SlicePlane>& planes, ViewGeometry& out,
                   std::vector<ShadedShape>& faces) {
    struct Box {
        Vec2 low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        Vec2 high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
    };
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    std::vector<Box> boxes(planes.size());
    std::vector<std::vector<CutFace>> cuts(planes.size());
    for (std::size_t n = 0; n < planes.size(); ++n) {
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            for (const auto& face : Sliced(bodies[i].shape, planes[n])) {
                builder.Add(all, face);
                faces.push_back({face, bodies[i].color});
                cuts[n].push_back(Outlined(face, frame, static_cast<int>(i)));
                for (const auto& [from, to] : cuts[n].back().outline) {
                    boxes[n].low = {std::min(boxes[n].low.u, from.u), std::min(boxes[n].low.v, from.v)};
                    boxes[n].high = {std::max(boxes[n].high.u, from.u), std::max(boxes[n].high.v, from.v)};
                }
            }
        }
    }
    if (faces.empty()) {
        out.error = "The slicing lines do not meet the model";
        return;
    }
    AddLines(all, frame, out);
    FindBounds(out);
    const Vec3 toward = TowardViewer(frame);
    for (std::size_t n = 0; n < planes.size(); ++n) {
        // The hatching of two slices on top of each other could not be told apart.
        bool isFree = std::abs(Dot(planes[n].normal, toward)) > 1.0e-3;
        for (std::size_t other = 0; other < planes.size() && isFree; ++other) {
            isFree = other == n || boxes[other].low.u >= boxes[n].high.u || boxes[other].high.u <= boxes[n].low.u ||
                     boxes[other].low.v >= boxes[n].high.v || boxes[other].high.v <= boxes[n].low.v;
        }
        if (isFree) {
            std::move(cuts[n].begin(), cuts[n].end(), std::back_inserter(out.cuts));
        }
    }
}

/// Whether the viewer looks at this flat face, rather than along it.
bool IsFacing(const TopoDS_Shape& face, const Frame& frame) {
    const BRepAdaptor_Surface surface(TopoDS::Face(face));
    return surface.GetType() == GeomAbs_Plane && std::abs(Dot(From(surface.Plane().Axis().Direction()), TowardViewer(frame))) > 1.0e-6;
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

/// The body as a section shows it that is turned flat.
TopoDS_Shape TurnedFlat(const Body& body, const Cut& cut, const std::vector<FlatStretch>& flat, const Frame& frame, int index, std::vector<Seam>& seams,
                      std::vector<CutFace>& cutFaces) {
    TopoDS_Compound pieces;
    BRep_Builder builder;
    builder.MakeCompound(pieces);
    bool any = false;
    for (std::size_t i = 0; i < flat.size(); ++i) {
        const TopoDS_Shape piece = PieceOf(body.shape, *cut.bent, flat[i]);
        if (piece.IsNull()) {
            continue;
        }
        any = true;
        builder.Add(pieces, piece);
        std::vector<std::pair<Vec2, Vec2>> outlines;
        if (!flat[i].isWhole) {
            for (auto& face : CutFaces(piece, {cut.at, cut.toward, {}}, frame, index)) {
                outlines.insert(outlines.end(), face.outline.begin(), face.outline.end());
                cutFaces.push_back(std::move(face));
            }
        }
        const auto add = [&](Seam& seam, Seam::Side& side) {
            side.cut.insert(side.cut.end(), outlines.begin(), outlines.end());
            AddToSeam(piece, *cut.bent, frame, seam.at, side.material);
        };
        if (i > 0) {
            add(seams[i - 1], seams[i - 1].after);
        }
        if (i < seams.size()) {
            add(seams[i], seams[i].before);
        }
    }
    return any ? TopoDS_Shape(pieces) : TopoDS_Shape();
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

/// A hole or shaft around a bend of the line is cut into pieces that are too small to have a center line of their own.
void AddSeamCenters(const std::vector<Body>& bodies, const Frame& frame, const BentCut& cut, const std::vector<FlatStretch>& flat, const DrawnLines& lines,
                    ViewGeometry& out) {
    for (std::size_t i = 0; i + 1 < flat.size(); ++i) {
        const auto isThere = [&](const Vec2& at) {
            return std::abs(AlongFlat(cut, Add(Mul(frame.right, at.u), Mul(frame.up, at.v))) - flat[i].to) < kSame;
        };
        for (const auto& body : bodies) {
            AddCenterLines(body.shape.Moved(TopLoc_Location(flat[i].motion)), frame, lines, out, [&](const CenterLine& line) { return isThere(line.from) && isThere(line.to); });
        }
    }
}

/// Where a section cuts the model, for the lines of threads.
std::vector<Opening> OpeningsOf(const Cut* cut, const std::vector<FlatStretch>& flat, const Frame& frame) {
    std::vector<Opening> out(1);
    if (!cut) {
        return out;
    }
    out[0].level = Dot(cut->toward, cut->at);
    if (!cut->bent) {
        return out;
    }
    // From one end to the other along the section
    const auto between = [&](std::optional<double> level, bool isSlanted, double from, double to) {
        out.push_back({level, isSlanted, [bent = *cut->bent, frame, from, to](const Vec2& at) {
            const double along = AlongFlat(bent, Add(Mul(frame.right, at.u), Mul(frame.up, at.v)));
            return along >= from && along < to;
        }});
    };
    constexpr double kFar = std::numeric_limits<double>::max();
    if (cut->bent->unfolds) {
        for (const auto& stretch : flat) {
            if (stretch.isWhole) {
                between(std::nullopt, false, stretch.openStart ? -kFar : stretch.from, stretch.openEnd ? kFar : stretch.to);
            }
        }
        return out;
    }
    const auto& line = cut->bent->line;
    const auto along = [&](const Vec2& at) { return AlongFlat(*cut->bent, Add(Mul(cut->bent->parent.right, at.u), Mul(cut->bent->parent.up, at.v))); };
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const double ahead = Dot(cut->bent->viewer, Unit(Sub(line[i + 1], line[i])));
        const bool isFirst = i == 0;
        const bool isLast = i + 2 == line.size();
        if (std::abs(ahead) > 1.0 - 1.0e-9) {
            if (isFirst && ahead < 0.0) {
                between(std::nullopt, false, -kFar, along(line[1]));
            } else if (isLast && ahead > 0.0) {
                between(std::nullopt, false, along(line[i]), kFar);
            }
            continue;
        }
        const double level = Dot(cut->toward, Add(Mul(cut->bent->parent.right, line[i].u), Mul(cut->bent->parent.up, line[i].v)));
        between(level, std::abs(ahead) > 1.0e-9, isFirst ? -kFar : along(line[i]), isLast ? kFar : along(line[i + 1]));
    }
    return out;
}

/// `faces` gets the shapes that the view shows.
ViewGeometry Compute(const std::vector<Body>& bodies, const std::vector<Trail>& trails, const Frame& frame, const Cuts& cuts,
                     std::vector<ShadedShape>& faces) {
    ViewGeometry out;
    const Cut* cut = cuts.half ? &*cuts.half : nullptr;
    try {
        if (!cuts.slices.empty()) {
            ComputeSlices(bodies, frame, cuts.slices, out, faces);
            return out;
        }
        TopoDS_Compound all;
        BRep_Builder builder;
        builder.MakeCompound(all);
        std::vector<TopoDS_Shape> left;
        StretchOutlines stretches;
        const bool unfolds = cut && cut->bent && cut->bent->unfolds;
        const auto flat = unfolds ? FlatStretches(*cut->bent) : std::vector<FlatStretch>{};
        std::vector<Seam> seams(flat.empty() ? 0 : flat.size() - 1);
        for (std::size_t i = 0; i < seams.size(); ++i) {
            seams[i].at = flat[i].to;
            seams[i].isOpen = flat[i].isWhole != flat[i + 1].isWhole;
        }
        std::vector<Body> turned; // Threads turn together with what they are on.
        const auto staysWhole = [&](const Body& body) { return cuts.whole.contains(body.id); };
        const auto isAnyLeft = [](const TopoDS_Shape& shape) { return !shape.IsNull() && TopExp_Explorer(shape, TopAbs_FACE).More(); };
        std::map<std::string, const FlatStretch*> homes; // Where a section that is turned flat shows a whole body
        for (const auto& body : bodies) {
            // A whole body is there when the section would show any of it.
            if (cut && staysWhole(body) && !unfolds) {
                left.push_back(isAnyLeft(cut->bent ? CutAlong(body.shape, *cut->bent).shape : Halved(body.shape, *cut, frame)) ? body.shape : TopoDS_Shape());
                continue;
            }
            if (cut && staysWhole(body)) {
                Bnd_Box bounds;
                BRepBndLib::Add(body.shape, bounds);
                const gp_Pnt middle = bounds.IsVoid() ? gp_Pnt() : gp_Pnt(0.5 * (bounds.CornerMin().XYZ() + bounds.CornerMax().XYZ()));
                const FlatStretch* home = nullptr;
                for (const auto& stretch : flat) {
                    const double along = AlongFlat(*cut->bent, From(middle.Transformed(stretch.motion)));
                    const bool holdsMiddle = along >= stretch.from - kSame && along <= stretch.to + kSame;
                    if ((!home || holdsMiddle) && isAnyLeft(PieceOf(body.shape, *cut->bent, stretch))) {
                        home = &stretch;
                    }
                }
                left.push_back(home ? body.shape.Moved(TopLoc_Location(home->motion)) : TopoDS_Shape());
                turned.push_back({body.id, {}, {}, body.color, {}});
                if (home) {
                    homes[body.id] = home;
                    turned.back().threads = body.threads;
                    for (auto& thread : turned.back().threads) {
                        thread.Move(home->motion);
                    }
                }
                continue;
            }
            if (unfolds) {
                left.push_back(TurnedFlat(body, *cut, flat, frame, static_cast<int>(left.size()), seams, out.cuts));
                turned.push_back({body.id, {}, {}, body.color, {}});
                for (const auto& thread : body.threads) {
                    for (const auto& stretch : flat) {
                        auto moved = thread;
                        moved.Move(stretch.motion);
                        if (Shows(*cut->bent, {{}, {}, stretch.from, stretch.to, stretch.openStart, stretch.openEnd, true, {}}, moved.Middle())) {
                            turned.back().threads.push_back(std::move(moved));
                            break;
                        }
                    }
                }
                continue;
            }
            if (cut && cut->bent) {
                auto result = CutAlong(body.shape, *cut->bent);
                left.push_back(std::move(result.shape));
                stretches.resize(result.faces.size());
                for (std::size_t i = 0; i < result.faces.size(); ++i) {
                    for (const auto& face : result.faces[i]) {
                        auto outlined = Outlined(face, frame, static_cast<int>(left.size()) - 1);
                        stretches[i].insert(stretches[i].end(), outlined.outline.begin(), outlined.outline.end());
                        if (IsFacing(face, frame)) {
                            out.cuts.push_back(std::move(outlined));
                        }
                    }
                }
                continue;
            }
            left.push_back(cut ? Halved(body.shape, *cut, frame) : body.shape);
        }
        std::vector<std::optional<double>> levels;
        if (!cuts.breakOuts.empty()) {
            const auto uncut = left;
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                if (staysWhole(bodies[i])) {
                    left[i] = {};
                }
            }
            auto opened = BrokenOut(std::move(left), cuts.breakOuts, frame);
            left = std::move(opened.shapes);
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                if (staysWhole(bodies[i])) {
                    left[i] = uncut[i];
                }
            }
            out.breakOutDepths = std::move(opened.depths);
            levels = std::move(opened.levels);
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                for (const auto& face : opened.cuts[i]) {
                    out.cuts.push_back(Outlined(face, frame, static_cast<int>(i)));
                }
            }
        }
        std::vector<TopoDS_Shape> shown;
        std::vector<const Body*> owners;
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            if (left[i].IsNull()) {
                continue;
            }
            if (cut && !cut->bent && !left[i].IsSame(bodies[i].shape)) {
                for (auto& face : CutFaces(left[i], *cut, frame, static_cast<int>(i))) {
                    out.cuts.push_back(std::move(face));
                }
            }
            builder.Add(all, left[i]);
            shown.push_back(left[i]);
            owners.push_back(unfolds ? &turned[i] : &bodies[i]);
            faces.push_back({left[i], bodies[i].color});
        }
        if (shown.empty()) {
            out.error = cut ? "The cutting line does not leave anything to see" : "There is no body to see";
            return out;
        }
        const double slack = AddLines(all, frame, out);
        FindBounds(out);

        const DrawnLines drawn(out.curves, slack);
        for (const auto& body : bodies) {
            const bool isWhole = cut && staysWhole(body);
            if (isWhole && unfolds) {
                if (const auto home = homes.find(body.id); home != homes.end()) {
                    const Body moved{body.id, body.shape.Moved(TopLoc_Location(home->second->motion)), body.edgeIds, body.color, {}};
                    AddSourceEdges(moved, frame, [](const Vec3&) { return true; }, drawn, out.edges);
                    AddSides(moved, frame, [](const Vec3&) { return true; }, drawn, out.sides);
                }
                continue;
            }
            if (unfolds) {
                AddTurnedEdges(body, frame, *cut->bent, flat, drawn, out);
                continue;
            }
            const auto isLeft = [cut, isWhole](const Vec3& at) { return !cut || isWhole || (cut->bent ? !IsTaken(*cut->bent, at) : Depth(*cut, at) < kSame); };
            AddSourceEdges(body, frame, isLeft, drawn, out.edges);
            AddSides(body, frame, isLeft, drawn, out.sides);
        }
        for (std::size_t i = 0; i < shown.size(); ++i) {
            const auto before = static_cast<std::ptrdiff_t>(out.holes.size());
            AddCenterLines(shown[i], frame, drawn, out);
            AddHoles(shown[i], frame, out);
            AddThreads(*owners[i], frame, out, before);
        }
        RoundRims(out);
        AddCenterMarks(out);
        AddHoleCircles(out);
        if (!trails.empty()) {
            AddTrails(trails, shown, frame, out);
            FindBounds(out);
        }
        MarkOutlines(out.curves, cuts.breakOuts, slack);
        if (unfolds) {
            AddSeamCenters(bodies, frame, *cut->bent, flat, drawn, out);
            HideSeams(*cut->bent, frame, seams, slack, out);
        } else if (cut && cut->bent) {
            HideBends(*cut->bent, frame, stretches, slack, out);
        }
        std::vector<PlacedThread> threads;
        std::vector<PlacedThread> uncut;
        for (const auto* owner : owners) {
            if (staysWhole(*owner)) {
                uncut.insert(uncut.end(), owner->threads.begin(), owner->threads.end());
                continue;
            }
            threads.insert(threads.end(), owner->threads.begin(), owner->threads.end());
        }
        auto openings = OpeningsOf(cut, flat, frame);
        for (std::size_t i = 0; i < cuts.breakOuts.size() && i < levels.size(); ++i) {
            if (levels[i]) {
                openings.push_back({levels[i], false, [outline = OutlineOf(cuts.breakOuts[i])](const Vec2& at) { return IsInside(outline, at); }});
            }
        }
        out.threadLines = ThreadLinesOf(threads, all, frame, openings);
        for (auto& line : uncut.empty() ? std::vector<ThreadLine>{} : ThreadLinesOf(uncut, all, frame, std::vector<Opening>(1))) {
            out.threadLines.push_back(std::move(line));
        }
        AddOverlays(cuts, frame, out);
    } catch (const Standard_Failure& failure) {
        out = {};
        out.error = std::string("This view could not be drawn: ") + failure.what();
    }
    return out;
}

void NoteCuts(ViewPrint& print, const Cuts& cuts) {
    print.Add(cuts.half ? 1.0 : 0.0);
    if (cuts.half) {
        print.Add(cuts.half->at);
        print.Add(cuts.half->toward);
        print.Add(cuts.half->bent ? 1.0 + static_cast<double>(cuts.half->bent->line.size()) : 0.0);
        if (const auto& bent = cuts.half->bent) {
            print.Add(bent->parent);
            print.Add(bent->viewer);
            print.Add(bent->unfolds ? 1.0 : 0.0);
            std::for_each(bent->line.begin(), bent->line.end(), [&](const Vec2& p) { print.Add(p); });
        }
    }
    print.Add(static_cast<double>(cuts.breakOuts.size()));
    for (const auto& breakOut : cuts.breakOuts) {
        print.Add(breakOut.smooth ? 1.0 : 0.0);
        print.Add(breakOut.depth ? 1.0 : 0.0);
        print.Add(breakOut.depth.value_or(0.0));
        print.Add(static_cast<double>(breakOut.outline.size()));
        std::for_each(breakOut.outline.begin(), breakOut.outline.end(), [&](const Vec2& p) { print.Add(p); });
    }
    print.Add(static_cast<double>(cuts.slices.size()));
    for (const auto& slice : cuts.slices) {
        print.Add(slice.at);
        print.Add(slice.normal);
    }
    print.Add(static_cast<double>(cuts.whole.size()));
    std::for_each(cuts.whole.begin(), cuts.whole.end(), [&](const std::string& body) { print.Add(body); });
}

/// Everything of a body that Compute uses, but for its shape. Its color only counts for shading.
void NoteBody(ViewPrint& print, const Body& body) {
    print.Add(body.id);
    print.AddPlace(body.shape);
    print.Add(static_cast<double>(body.edgeIds.size()));
    std::for_each(body.edgeIds.begin(), body.edgeIds.end(), [&](const std::string& edge) { print.Add(edge); });
    print.Add(static_cast<double>(body.threads.size()));
    for (const auto& t : body.threads) {
        print.Add(t.name);
        for (const auto& v : {t.at, t.along, t.from, t.to}) {
            print.Add(v);
        }
        for (const double value : {t.diameter, t.length, t.depth, t.other, t.pitch, t.isHole ? 1.0 : 0.0, t.isCut ? 1.0 : 0.0, t.stops ? 1.0 : 0.0}) {
            print.Add(value);
        }
    }
}

/// The edges of a flat pattern get names of their own. The names hold the number of edges, so that a
/// dimension on a part that has changed is lost rather than on another edge.
ViewGeometry Unfolded(const FlatSheet& sheet) {
    ViewGeometry out;
    const auto addEdge = [&](const Curve& curve, const std::string& name) {
        SourceEdge edge;
        edge.body = sheet.body;
        edge.edge = name;
        edge.points = curve.points;
        edge.start = curve.points.front();
        edge.end = curve.points.back();
        edge.middle = curve.points.size() > 2 ? curve.points[curve.points.size() / 2] : Middle(edge.start, edge.end);
        edge.visible = true;
        if (curve.kind == Curve::Kind::Line) {
            edge.kind = SourceEdge::Kind::Line;
            edge.points = {edge.start, edge.middle, edge.end};
        } else if (curve.kind == Curve::Kind::Arc) {
            edge.kind = SourceEdge::Kind::Circle;
            edge.center = curve.center;
            edge.radius = curve.radius;
            edge.sweep = curve.sweep;
        }
        out.edges.push_back(std::move(edge));
    };
    const std::string count = "/" + std::to_string(sheet.outline.size());
    for (std::size_t i = 0; i < sheet.outline.size(); ++i) {
        const auto& curve = sheet.outline[i];
        out.curves.push_back({curve, LineClass::Visible});
        addEdge(curve, "flat " + std::to_string(i + 1) + count);
        if (curve.kind == Curve::Kind::Arc && curve.sweep > 2.0 * kPi - 1.0e-6) {
            out.holes.push_back({curve.center, 2.0 * curve.radius});
        }
    }
    FindBounds(out);
    for (std::size_t i = 0; i < sheet.forms.size(); ++i) {
        out.curves.push_back({sheet.forms[i], LineClass::Tangent});
        addEdge(sheet.forms[i], "form " + std::to_string(i + 1) + "/" + std::to_string(sheet.forms.size()));
    }
    for (const auto& bend : sheet.bends) {
        for (std::size_t i = 0; i < bend.lines.size(); ++i) {
            const Curve line = Line(bend.lines[i].first, bend.lines[i].second);
            out.curves.push_back({line, LineClass::Bend});
            addEdge(line, bend.id + " " + std::to_string(i + 1) + "/" + std::to_string(bend.lines.size()));
        }
    }
    out.bends = sheet.bends;
    out.punches = sheet.punches;
    AddCenterMarks(out);
    return out;
}

/// Keeps what lies in a circle or a rectangle, for a detail view or a cropped one.
ViewGeometry Clip(const ViewGeometry& parent, const Region& region) {
    ViewGeometry out;
    out.error = parent.error;
    out.cuts = parent.cuts;
    out.breakOutDepths = parent.breakOutDepths;
    out.threads = parent.threads;
    out.clips = parent.clips;
    out.clips.push_back(region);
    const auto inside = [&](const Vec2& p) { return region.Contains(p, kSame); };
    const auto clip = [&](const Curve& curve, const auto& add) {
        const auto& points = curve.points;
        if (curve.kind != Curve::Kind::Line && std::all_of(points.begin(), points.end(), inside)) {
            add(curve);
            return;
        }
        Curve piece;
        piece.kind = curve.kind == Curve::Kind::Line ? Curve::Kind::Line : Curve::Kind::Polyline;
        const auto flush = [&] {
            if (piece.points.size() >= 2) {
                add(piece);
            }
            piece.points.clear();
        };
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const Vec2 way = Sub(points[i + 1], points[i]);
            const auto [t0, t1] = region.Inside(points[i], points[i + 1]);
            if (t1 <= t0) {
                flush();
                continue;
            }
            if (t0 > 0.0 || piece.points.empty()) {
                flush();
                piece.points.push_back(Add(points[i], Mul(way, t0)));
            }
            piece.points.push_back(Add(points[i], Mul(way, t1)));
            if (t1 < 1.0) {
                flush();
            }
        }
        flush();
    };
    for (const auto& drawn : parent.curves) {
        clip(drawn.curve, [&](const Curve& piece) { out.curves.push_back({piece, drawn.line}); });
    }
    for (const auto& line : parent.threadLines) {
        clip(line.curve, [&](const Curve& piece) { out.threadLines.push_back({piece, line.kind, line.hidden}); });
    }
    for (auto edge : parent.edges) {
        const bool any = std::any_of(edge.points.begin(), edge.points.end(), inside);
        edge.visible = edge.visible && any;
        edge.hidden = edge.hidden && any;
        out.edges.push_back(std::move(edge));
    }
    for (auto side : parent.sides) {
        const bool any = std::any_of(side.points.begin(), side.points.end(), inside);
        side.visible = side.visible && any;
        side.hidden = side.hidden && any;
        out.sides.push_back(std::move(side));
    }
    std::copy_if(parent.labels.begin(), parent.labels.end(), std::back_inserter(out.labels), [&](const BuildingLabel& label) { return inside(label.at); });
    out.holeCircles = parent.holeCircles;
    for (const auto& [from, to] : {std::pair{&parent.marks, &out.marks}, std::pair{&parent.arcMarks, &out.arcMarks}}) {
        for (const auto& mark : *from) {
            if (inside(mark.at) && (!region.round || mark.radius < Distance(region.from, region.to))) {
                to->push_back(mark);
            }
        }
    }
    for (const auto& line : parent.centerLines) {
        if (region.round) {
            if (inside(line.from) && inside(line.to)) {
                out.centerLines.push_back(line);
            }
        } else if (const auto [t0, t1] = region.Inside(line.from, line.to); t0 < t1) {
            const Vec2 way = Sub(line.to, line.from);
            out.centerLines.push_back({Add(line.from, Mul(way, t0)), Add(line.from, Mul(way, t1)), line.hidden, line.radius});
        }
    }
    for (const auto& size : parent.sizes) {
        if (inside(size.places[0].first) && (size.isCircle || inside(size.places[1].first))) {
            out.sizes.push_back(size);
        }
    }
    for (const auto& hole : parent.holes) {
        if (inside(hole.at)) {
            out.holes.push_back(hole);
        }
    }
    out.low = region.Low();
    out.high = region.High();
    return out;
}

std::string Key(const Frame& frame, const Cuts& cuts) {
    std::ostringstream key;
    key.precision(12);
    const auto add = [&key](const Vec3& v) { key << v.x << ' ' << v.y << ' ' << v.z << ' '; };
    add(frame.right);
    add(frame.up);
    if (cuts.half) {
        add(cuts.half->at);
        add(cuts.half->toward);
        if (cuts.half->bent) {
            key << (cuts.half->bent->unfolds ? "flat " : "bent ");
            for (const auto& p : cuts.half->bent->line) {
                key << p.u << ',' << p.v << ' ';
            }
        }
    }
    for (const auto& breakOut : cuts.breakOuts) {
        key << "out " << breakOut.smooth << ' ';
        if (breakOut.depth) {
            key << *breakOut.depth << ' ';
        }
        for (const auto& p : breakOut.outline) {
            key << p.u << ',' << p.v << ' ';
        }
    }
    for (const auto& plane : cuts.slices) {
        key << "slice ";
        add(plane.at);
        add(plane.normal);
    }
    for (const auto& overlay : cuts.overlays) {
        key << "over " << overlay.get() << ' ';
    }
    for (const auto& body : cuts.whole) {
        key << "whole " << body << ' ';
    }
    return key.str();
}

} // namespace

namespace {

/// Whether two states of a part have all their corners in the same places.
bool StandAlike(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> one;
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> two;
    TopExp::MapShapes(a, TopAbs_VERTEX, one);
    TopExp::MapShapes(b, TopAbs_VERTEX, two);
    if (one.Extent() != two.Extent()) {
        return false;
    }
    for (int i = 1; i <= one.Extent(); ++i) {
        if (BRep_Tool::Pnt(TopoDS::Vertex(one.FindKey(i))).Distance(BRep_Tool::Pnt(TopoDS::Vertex(two.FindKey(i)))) > 1.0e-6) {
            return false;
        }
    }
    return true;
}

/// Adds the sizes that lie in the plane of the view.
void AddSizes(const std::vector<ModelDimension>& dimensions, const std::function<bool(const ModelDimension&)>& isShown, const Frame& frame, ViewGeometry& out) {
    constexpr double kLean = 1.0e-4; // Sine of an angle that counts as none
    const Vec3 toward = TowardViewer(frame);
    const auto reach = [](const Vec3& a) { return std::sqrt(Dot(a, a)); };
    for (const auto& each : dimensions) {
        const Vec3 normal = Unit(Cross(each.frame.right, each.frame.up));
        if ((each.flat && reach(Cross(normal, toward)) > kLean) || !isShown(each)) {
            continue;
        }
        ViewSize size;
        size.id = each.id;
        size.feature = each.feature;
        size.text = each.size.text;
        size.middle = Project(frame, each.middle);
        size.away = Sub(Project(frame, each.at), size.middle);
        const auto& places = each.size.places;
        if (IsRound(size.text.kind)) {
            if (places.size() != 1 || reach(Cross(Unit(places[0].direction), toward)) > kLean) {
                continue;
            }
            const Vec2 center = Project(frame, places[0].point);
            size.isCircle = true;
            size.radius = places[0].radius;
            size.places[0] = {center, center};
            size.sweep = places[0].sweep > 0.0 ? places[0].sweep : 2.0 * kPi;
            if (places[0].sweep > 0.0 && places[0].outline.size() == 1) {
                const Vec2 middle = Sub(Project(frame, places[0].outline[0]), center);
                size.start = std::atan2(middle.v, middle.u) - 0.5 * size.sweep;
                size.away = middle;
            }
            out.sizes.push_back(std::move(size));
            continue;
        }
        if (places.size() != 2) {
            continue;
        }
        for (std::size_t i = 0; i < 2; ++i) {
            const bool isLine = places[i].kind == ModelPlace::Kind::Line && places[i].outline.size() == 2;
            size.places[i] = {Project(frame, isLine ? places[i].outline[0] : places[i].point), Project(frame, isLine ? places[i].outline[1] : places[i].point)};
        }
        if (size.text.kind != DimensionKind::Angle) {
            // Level on the model can be upright in the view.
            const Vec3 span = Add(places[1].point, Mul(places[0].point, -1.0));
            const Vec3 along = size.text.kind == DimensionKind::Horizontal ? each.frame.right : size.text.kind == DimensionKind::Vertical ? each.frame.up
                                                                                                                                       : span;
            const bool isAligned = size.text.kind == DimensionKind::Aligned;
            if (reach(along) < kSame || std::abs(Dot(Unit(along), toward)) > kLean) {
                continue;
            }
            const Vec2 way = Unit(Project(frame, along));
            if (std::abs(way.v) < kLean) {
                size.text.kind = DimensionKind::Horizontal;
            } else if (std::abs(way.u) < kLean) {
                size.text.kind = DimensionKind::Vertical;
            } else if (!isAligned) {
                continue;
            }
            if (Length(size.away) < kSame) {
                size.away = Left(way);
            }
        }
        out.sizes.push_back(std::move(size));
    }
}

/// The bodies that a view is limited to, or empty for all of them.
using Choice = std::set<std::string>;

constexpr double kTouch = 1.0e-3; // mm between things that count as touching

Bnd_Box BoxAround(const TopoDS_Shape& shape) {
    Bnd_Box box;
    BRepBndLib::Add(shape, box);
    if (!box.IsVoid()) {
        box.Enlarge(kTouch);
    }
    return box;
}

double DistanceBetween(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    const BRepExtrema_DistShapeShape found(a, b);
    return found.IsDone() ? found.Value() : std::numeric_limits<double>::max();
}

/// The places on the model that a size holds on to.
std::vector<Vec3> PointsOf(const ModelSize& size) {
    std::vector<Vec3> out;
    for (const auto& place : size.places) {
        if (place.outline.empty()) {
            out.push_back(place.point);
        }
        out.insert(out.end(), place.outline.begin(), place.outline.end());
    }
    return out;
}

/// The bodies that all of these points are on, or closest to. More than one where they touch. None when
/// no body reaches all of the points.
Choice OwnersOf(const std::vector<Vec3>& points, const std::vector<Body>& bodies, const std::vector<Bnd_Box>& boxes) {
    std::vector<std::size_t> near;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const auto isInside = [&](const Vec3& p) { return !boxes[i].IsOut(gp_Pnt(p.x, p.y, p.z)); };
        if (bodies[i].id != kWeldBody && !boxes[i].IsVoid() && std::all_of(points.begin(), points.end(), isInside)) {
            near.push_back(i);
        }
    }
    Choice out;
    if (near.size() == 1) {
        out.insert(bodies[near.front()].id);
        return out;
    }
    std::vector<double> away;
    for (const auto i : near) {
        double most = 0.0;
        for (const auto& p : points) {
            most = std::max(most, DistanceBetween(BRepBuilderAPI_MakeVertex(gp_Pnt(p.x, p.y, p.z)).Shape(), bodies[i].shape));
        }
        away.push_back(most);
    }
    for (std::size_t k = 0; k < near.size(); ++k) {
        if (away[k] < *std::min_element(away.begin(), away.end()) + kTouch) {
            out.insert(bodies[near[k]].id);
        }
    }
    return out;
}

bool HaveCommon(const Choice& a, const Choice& b) {
    return std::any_of(a.begin(), a.end(), [&](const std::string& each) { return b.contains(each); });
}

} // namespace

struct Model::Impl : std::enable_shared_from_this<Model::Impl> {
    std::vector<ModelDimension> dimensions;
    std::optional<BuildingPainter> building;
    std::map<int, ModelSource> sources; // When there are any, they do everything, and the rest is empty.
    std::vector<ModelAnnotation> annotations;
    std::vector<Body> bodies;
    std::vector<Arrangement> arrangements;
    std::map<std::string, std::shared_ptr<const ViewGeometry>> known;
    std::vector<FlatSheet> flats;
    std::map<const ViewGeometry*, std::vector<ShadedShape>> faces; // Of the views in `known`
    std::map<std::string, std::shared_ptr<const Raster>> shaded;

    Poser poser;
    struct Moved {
        std::shared_ptr<const std::vector<TopoDS_Shape>> shapes;
        std::string error;
    };
    std::map<std::string, Moved> overlaid;

    std::vector<std::pair<std::string, Bnd_Box>> extents; // Around each body, for what stands for a view until it is finished
    std::vector<Choice> annotated;                        // The bodies that each annotation is on

    // Found when the first view of some of the bodies needs them. Only for a job, see Work.
    std::map<const TopoDS_TShape*, std::string> contents; // As ContentOf, of the bodies
    std::vector<Bnd_Box> boxes;
    std::map<std::string, Choice> sized; // By the ID of the size
    std::map<std::size_t, Choice> joined; // By the index of a weld bead: the bodies that it touches

    const std::vector<Bnd_Box>& Boxes() {
        if (boxes.empty()) {
            std::transform(bodies.begin(), bodies.end(), std::back_inserter(boxes), [](const Body& body) { return BoxAround(body.shape); });
        }
        return boxes;
    }

    bool IsSizeOf(const ModelDimension& size, const Choice& chosen) {
        if (chosen.empty()) {
            return true;
        }
        const auto [it, isNew] = sized.try_emplace(size.id);
        if (isNew) {
            it->second = OwnersOf(PointsOf(size.size), bodies, Boxes());
        }
        return HaveCommon(it->second, chosen);
    }

    /// The bodies that a view of `chosen` draws. A weld is there when all that it joins is.
    std::vector<Body> Limited(const Choice& chosen) {
        std::vector<Body> out;
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            if (bodies[i].id != kWeldBody) {
                if (chosen.contains(bodies[i].id)) {
                    out.push_back(bodies[i]);
                }
                continue;
            }
            const auto [it, isNew] = joined.try_emplace(i);
            for (std::size_t k = 0; isNew && k < bodies.size(); ++k) {
                if (bodies[k].id != kWeldBody && !Boxes()[i].IsOut(Boxes()[k]) && DistanceBetween(bodies[i].shape, bodies[k].shape) < kTouch) {
                    it->second.insert(bodies[k].id);
                }
            }
            if (!it->second.empty() && std::includes(chosen.begin(), chosen.end(), it->second.begin(), it->second.end())) {
                out.push_back(bodies[i]);
            }
        }
        return out;
    }

    static std::string KeyOf(const Choice& chosen) {
        std::string key = chosen.empty() ? "" : " only";
        for (const auto& body : chosen) {
            key += ' ' + std::to_string(body.size()) + ':' + body;
        }
        return key;
    }

    /// The parts that stand somewhere else in this overlay than in the view.
    const Moved& PartsOf(const Overlay& overlay, int arrangement, const Choice& chosen) {
        std::ostringstream key;
        key.precision(12);
        key << static_cast<int>(overlay.kind) << ' ' << overlay.arrangement << ' ' << overlay.value << ' ' << arrangement << ' ' << overlay.target << KeyOf(chosen);
        const auto isShown = [&](const std::string& body) { return chosen.empty() || chosen.contains(body); };
        const auto [it, isNew] = overlaid.try_emplace(key.str());
        if (!isNew) {
            return it->second;
        }
        std::vector<TopoDS_Shape> found;
        const auto shiftOf = [&](int id, const std::string& body) {
            for (const auto& each : arrangements) {
                if (const auto by = each.moved.find(body); each.id == id && by != each.moved.end()) {
                    return by->second;
                }
            }
            return Vec3{};
        };
        if (overlay.kind == Overlay::Kind::Arrangement) {
            const auto to = std::find_if(arrangements.begin(), arrangements.end(), [&](const Arrangement& each) { return each.id == overlay.arrangement; });
            if (overlay.arrangement != 0 && to == arrangements.end()) {
                it->second.error = "The exploded view that an overlay shows is gone";
            } else {
                for (const auto& body : bodies) {
                    const Vec3 by = shiftOf(overlay.arrangement, body.id);
                    const Vec3 way = Add(by, Mul(shiftOf(arrangement, body.id), -1.0));
                    if (body.id == kWeldBody || !isShown(body.id) || std::hypot(way.x, way.y, way.z) < kSame || (overlay.arrangement != 0 && to->hidden.contains(body.id))) {
                        continue;
                    }
                    gp_Trsf motion;
                    motion.SetTranslation(gp_Vec(by.x, by.y, by.z));
                    found.push_back(body.shape.Moved(TopLoc_Location(motion)));
                }
            }
        } else if (!poser) {
            it->second.error = "The joint or parameter of an overlay is gone";
        } else if (auto posed = poser(overlay); !posed) {
            it->second.error = posed.error;
        } else {
            for (const auto& part : posed.value) {
                const kernel::Shape drawn = kernel::WithoutMeshes(part.shape);
                const TopoDS_Shape& shape = kernel::OcctShape(drawn);
                const auto was = std::find_if(bodies.begin(), bodies.end(), [&](const Body& each) { return each.id == part.id; });
                if (!shape.IsNull() && isShown(part.id) && (was == bodies.end() || !StandAlike(was->shape, shape))) {
                    found.push_back(BRepBuilderAPI_Copy(shape).Shape());
                }
            }
        }
        it->second.shapes = std::make_shared<const std::vector<TopoDS_Shape>>(std::move(found));
        return it->second;
    }

    /// As Compute, or the same view from before. `needsFaces` when the view is shaded, which a kept view of a cut model
    /// cannot be.
    ViewGeometry Drawn(const std::vector<Body>& of, const std::vector<Trail>& trails, const Frame& frame, const Cuts& cuts, bool needsFaces,
                       std::vector<ShadedShape>& seen) {
        const bool isCut = cuts.half || !cuts.breakOuts.empty() || !cuts.slices.empty();
        if (!AreViewsKept() || !cuts.overlays.empty() || (needsFaces && isCut)) {
            CountComputed();
            return Compute(of, trails, frame, cuts, seen);
        }
        ViewPrint print;
        print.Add(frame);
        NoteCuts(print, cuts);
        for (const auto& body : of) {
            const auto [content, isNew] = contents.try_emplace(body.shape.TShape().get());
            if (isNew) {
                content->second = ContentOf(body.shape);
            }
            print.Add(content->second);
            NoteBody(print, body);
        }
        for (const auto& trail : trails) {
            print.Add(trail.from);
            print.Add(trail.to);
        }
        const std::string name = print.Name();
        if (auto kept = ReadView(name)) {
            if (!isCut) {
                std::transform(of.begin(), of.end(), std::back_inserter(seen), [](const Body& body) { return ShadedShape{body.shape, body.color}; });
            }
            return std::move(*kept);
        }
        CountComputed();
        auto view = Compute(of, trails, frame, cuts, seen);
        if (view.error.empty()) {
            KeepView(name, view);
        }
        return view;
    }

    ViewGeometry Arranged(int id, const Choice& chosen, const Frame& frame, const Cuts& cuts, bool needsFaces, std::vector<ShadedShape>& seen) {
        if (chosen.empty()) {
            return Arranged(id, bodies, frame, cuts, needsFaces, seen);
        }
        const auto some = Limited(chosen);
        if (some.empty()) {
            ViewGeometry lost;
            lost.error = "The bodies that this view shows are gone";
            return lost;
        }
        return Arranged(id, some, frame, cuts, needsFaces, seen);
    }

    ViewGeometry Arranged(int id, const std::vector<Body>& of, const Frame& frame, const Cuts& cuts, bool needsFaces, std::vector<ShadedShape>& seen) {
        if (id == 0) {
            return Drawn(of, {}, frame, cuts, needsFaces, seen);
        }
        const auto it = std::find_if(arrangements.begin(), arrangements.end(), [id](const Arrangement& each) { return each.id == id; });
        if (it == arrangements.end()) {
            ViewGeometry lost;
            lost.error = "The exploded view that this one shows is gone";
            return lost;
        }
        std::vector<Body> placed;
        std::vector<Trail> trails;
        for (const auto& body : of) {
            // Weld beads belong to the parts together.
            if (it->hidden.contains(body.id) || body.id == kWeldBody) {
                continue;
            }
            placed.push_back(body);
            const auto by = it->moved.find(body.id);
            if (by == it->moved.end() || std::hypot(by->second.x, by->second.y, by->second.z) < kSame) {
                continue;
            }
            gp_Trsf motion;
            motion.SetTranslation(gp_Vec(by->second.x, by->second.y, by->second.z));
            placed.back().shape = body.shape.Moved(TopLoc_Location(motion));
            for (auto& thread : placed.back().threads) {
                thread.Move(motion);
            }
            if (it->trails) {
                Bnd_Box box;
                BRepBndLib::Add(body.shape, box);
                const Vec3 middle = Mul(Add(From(box.CornerMin()), From(box.CornerMax())), 0.5);
                trails.push_back({middle, Add(middle, by->second)});
            }
        }
        return Drawn(placed, trails, frame, cuts, needsFaces, seen);
    }

    // --- In the background ---
    bool background = false;
    bool stopped = false;
    bool abandoned = false; // The model is gone.
    mutable int guesses = 0;
    std::set<std::string> asked;
    std::function<void()> finished;
    mutable std::mutex mutex;         // For everything here but the bodies and extents
    std::condition_variable changed;

    /// Runs `job` at once, or later when this model works in the background, and waits for it a moment.
    /// What the job returns puts its result in place. `lock` holds the mutex, and `job` runs without it.
    template <class Job>
    void Work(std::unique_lock<std::mutex>& lock, const std::string& key, Job job) {
        if (!background) {
            lock.unlock();
            std::unique_lock computing(Computing());
            auto store = job(*this);
            computing.unlock();
            lock.lock();
            store();
            return;
        }
        if (stopped || !asked.insert(key).second) {
            return;
        }
        RunLater([self = shared_from_this(), key, job = std::move(job)]() {
            {
                const std::lock_guard own(self->mutex);
                if (self->abandoned || !self->asked.contains(key)) {
                    return;
                }
            }
            std::unique_lock computing(Computing());
            auto store = job(*self);
            computing.unlock();
            const std::lock_guard own(self->mutex);
            store();
            self->asked.erase(key);
            self->changed.notify_all();
            if (self->finished) {
                self->finished();
            }
        });
        changed.wait_for(lock, patience, [&]() { return !asked.contains(key); });
    }

    [[nodiscard]] std::shared_ptr<const ViewGeometry> BuildingGeometry(const BuildingView& view, double scale) {
        ViewGeometry lost;
        if (!building) {
            lost.error = "The building of this view is gone";
            return std::make_shared<const ViewGeometry>(std::move(lost));
        }
        const std::string key = drawing::KeyOf(view, scale);
        std::unique_lock lock(mutex);
        if (const auto it = known.find(key); it != known.end()) {
            return it->second;
        }
        Work(lock, key, [key, view, scale](Impl& impl) {
            ViewGeometry found;
            try {
                found = impl.building->draw(view, scale);
            } catch (const std::exception& failure) {
                found.error = std::string("This view could not be drawn: ") + failure.what();
            }
            return [&impl, key, done = std::make_shared<const ViewGeometry>(std::move(found))]() mutable { impl.known.try_emplace(key, std::move(done)); };
        });
        if (const auto it = known.find(key); it != known.end()) {
            return it->second;
        }
        ++guesses;
        return std::make_shared<const ViewGeometry>(UnfinishedBuilding(*building, view));
    }

    /// What stands for a view until it is finished.
    [[nodiscard]] std::shared_ptr<const ViewGeometry> Placeholder(const Frame& frame, const Choice& chosen) const {
        ++guesses;
        ViewGeometry out;
        out.pending = true;
        bool isFirst = true;
        for (const auto& [body, bounds] : extents) {
            if (!chosen.empty() && !chosen.contains(body)) {
                continue;
            }
            const gp_Pnt low = bounds.CornerMin();
            const gp_Pnt high = bounds.CornerMax();
            for (const double x : {low.X(), high.X()}) {
                for (const double y : {low.Y(), high.Y()}) {
                    for (const double z : {low.Z(), high.Z()}) {
                        const Vec2 at = Project(frame, {x, y, z});
                        out.low = isFirst ? at : Vec2{std::min(out.low.u, at.u), std::min(out.low.v, at.v)};
                        out.high = isFirst ? at : Vec2{std::max(out.high.u, at.u), std::max(out.high.v, at.v)};
                        isFirst = false;
                    }
                }
            }
        }
        return std::make_shared<const ViewGeometry>(std::move(out));
    }
};

Model::Model(std::vector<ModelBody> bodies, std::vector<ModelAnnotation> annotations, std::vector<Arrangement> arrangements,
             std::vector<FlatSheet> flats)
    : impl_(std::make_shared<Impl>()) {
    impl_->arrangements = std::move(arrangements);
    impl_->annotations = std::move(annotations);
    impl_->flats = std::move(flats);
    for (auto& body : bodies) {
        // A mesh has no edges to draw, and cutting it for a section would fail.
        const kernel::Shape drawn = kernel::WithoutMeshes(body.shape);
        const TopoDS_Shape& shape = kernel::OcctShape(drawn);
        if (!shape.IsNull()) {
            // Working out hidden lines writes to the shape. A copy keeps the order of the edges.
            impl_->bodies.push_back({std::move(body.id), BRepBuilderAPI_Copy(shape).Shape(), std::move(body.edgeIds), body.color, PlacedThreads(shape, body.threads), body.staysWhole});
        }
    }
    for (const auto& annotation : impl_->annotations) {
        for (const auto& bead : annotation.weld ? annotation.weld->beads : std::vector<kernel::Shape>{}) {
            impl_->bodies.push_back({kWeldBody, BRepBuilderAPI_Copy(kernel::OcctShape(bead)).Shape(), {}, {0.62, 0.60, 0.57}});
        }
    }
    if (!impl_->annotations.empty()) { // Now, because later another thread may be at work on the bodies.
        std::vector<Bnd_Box> boxes;
        std::transform(impl_->bodies.begin(), impl_->bodies.end(), std::back_inserter(boxes), [](const Body& body) { return BoxAround(body.shape); });
        for (const auto& annotation : impl_->annotations) {
            const auto* size = std::get_if<ModelSize>(&annotation.content);
            impl_->annotated.push_back(OwnersOf(size && !size->places.empty() ? PointsOf(*size) : std::vector<Vec3>{annotation.tip}, impl_->bodies, boxes));
        }
    }
}

std::shared_ptr<Model> Model::Of(std::map<int, ModelSource> sources) {
    auto all = std::make_shared<Model>(std::vector<ModelBody>{});
    all->impl_->sources = std::move(sources);
    return all;
}

Model::~Model() {
    const std::lock_guard lock(impl_->mutex);
    impl_->abandoned = true;
    impl_->finished = nullptr;
}

void Model::WorkInBackground() {
    for (const auto& [id, source] : impl_->sources) {
        if (source.model) {
            source.model->WorkInBackground();
        }
    }
    for (const auto& body : impl_->bodies) {
        Bnd_Box bounds;
        BRepBndLib::Add(body.shape, bounds);
        if (!bounds.IsVoid()) {
            impl_->extents.emplace_back(body.id, bounds);
        }
    }
    impl_->background = true;
}

void Model::OnFinished(std::function<void()> call) const {
    for (const auto& [id, source] : impl_->sources) {
        if (source.model) {
            source.model->OnFinished(call);
        }
    }
    const std::lock_guard lock(impl_->mutex);
    impl_->finished = std::move(call);
}

int Model::Waiting() const {
    int waiting = 0;
    for (const auto& [id, source] : impl_->sources) {
        waiting += source.model ? source.model->Waiting() : 0;
    }
    const std::lock_guard lock(impl_->mutex);
    return waiting + static_cast<int>(impl_->asked.size());
}

int Model::Guesses() const {
    int guesses = 0;
    for (const auto& [id, source] : impl_->sources) {
        guesses += source.model ? source.model->Guesses() : 0;
    }
    const std::lock_guard lock(impl_->mutex);
    return guesses + impl_->guesses;
}

void Model::Stop() const {
    for (const auto& [id, source] : impl_->sources) {
        if (source.model) {
            source.model->Stop();
        }
    }
    const std::lock_guard lock(impl_->mutex);
    impl_->stopped = true;
    impl_->asked.clear();
}

void Model::Continue() const {
    for (const auto& [id, source] : impl_->sources) {
        if (source.model) {
            source.model->Continue();
        }
    }
    const std::lock_guard lock(impl_->mutex);
    impl_->stopped = false;
}

bool Model::IsStopped() const {
    if (std::any_of(impl_->sources.begin(), impl_->sources.end(), [](const auto& each) { return each.second.model && each.second.model->IsStopped(); })) {
        return true;
    }
    const std::lock_guard lock(impl_->mutex);
    return impl_->stopped;
}

const std::vector<ModelAnnotation>& Model::Annotations(int source) const {
    const auto it = impl_->sources.find(source);
    return it != impl_->sources.end() && it->second.model ? it->second.model->Annotations() : impl_->annotations;
}

std::vector<ModelAnnotation> Model::Annotations(const Sheet& sheet, const View& view) const {
    if (const auto it = impl_->sources.find(SourceOf(sheet, view)); it != impl_->sources.end() && it->second.model) {
        return it->second.model->Annotations(sheet, view);
    }
    const auto& bodies = BodiesOf(sheet, view);
    if (bodies.empty()) {
        return impl_->annotations;
    }
    const Choice chosen(bodies.begin(), bodies.end());
    std::vector<ModelAnnotation> out;
    for (std::size_t i = 0; i < impl_->annotations.size(); ++i) {
        if (HaveCommon(impl_->annotated[i], chosen)) {
            out.push_back(impl_->annotations[i]);
        }
    }
    return out;
}

const std::vector<FlatSheet>& Model::Flats(int source) const {
    const auto it = impl_->sources.find(source);
    return it != impl_->sources.end() && it->second.model ? it->second.model->Flats() : impl_->flats;
}

std::vector<std::string> Model::StayingWhole(int source) const {
    if (const auto it = impl_->sources.find(source); it != impl_->sources.end() && it->second.model) {
        return it->second.model->StayingWhole();
    }
    std::vector<std::string> out;
    for (const auto& body : impl_->bodies) {
        if (body.staysWhole) {
            out.push_back(body.id);
        }
    }
    return out;
}

void Model::SetPoser(Poser poser) {
    impl_->poser = std::move(poser);
}

void Model::SetDimensions(std::vector<ModelDimension> dimensions) {
    impl_->dimensions = std::move(dimensions);
}

void Model::SetBuilding(BuildingPainter painter) {
    impl_->building = std::move(painter);
}

bool Model::Empty() const {
    return impl_->bodies.empty() && !impl_->building &&
           std::all_of(impl_->sources.begin(), impl_->sources.end(), [](const auto& each) { return !each.second.model || each.second.model->Empty(); });
}

std::shared_ptr<const ViewGeometry> Model::Geometry(const Sheet& sheet, const View& view) const {
    if (view.kind == ViewKind::Draft) {
        return std::make_shared<const ViewGeometry>(DraftGeometry(sheet, view));
    }
    if (!impl_->sources.empty()) {
        const auto it = impl_->sources.find(SourceOf(sheet, view));
        if (it != impl_->sources.end() && it->second.model) {
            return it->second.model->Geometry(sheet, view);
        }
        ViewGeometry lost;
        lost.error = it == impl_->sources.end() || it->second.error.empty() ? "The file that this view shows is gone" : it->second.error;
        return std::make_shared<const ViewGeometry>(std::move(lost));
    }
    if (view.kind == ViewKind::Base && view.building && !view.crop) {
        return impl_->BuildingGeometry(*view.building, view.scale);
    }
    const auto& bodies = BodiesOf(sheet, view);
    const Choice chosen(bodies.begin(), bodies.end());
    std::string key;
    std::string overlayError;
    Cuts cuts;
    const View* parent = FindView(sheet, view.parent);
    if ((view.kind == ViewKind::Detail || view.kind == ViewKind::Section) && !parent) {
        ViewGeometry lost;
        lost.error = "The view that this one was made from is gone";
        return std::make_shared<const ViewGeometry>(std::move(lost));
    }
    if (view.kind == ViewKind::Base && !view.flat.empty() && !view.crop) {
        const std::lock_guard lock(impl_->mutex);
        auto& flat = impl_->known["flat " + view.flat];
        if (!flat) {
            const auto it = std::find_if(impl_->flats.begin(), impl_->flats.end(), [&](const FlatSheet& sheetOf) { return sheetOf.body == view.flat; });
            ViewGeometry found;
            if (it != impl_->flats.end()) {
                found = Unfolded(*it);
            } else {
                found.error = "The sheet metal part of this flat pattern is gone";
            }
            flat = std::make_shared<const ViewGeometry>(std::move(found));
        }
        return flat;
    }
    std::shared_ptr<const ViewGeometry> whole;
    Region region;
    if (view.kind == ViewKind::Detail) {
        View from = *parent;
        from.shaded = view.shaded;
        whole = Geometry(sheet, from);
        region = DetailRegion(view);
    } else if (view.crop) {
        View uncropped = view;
        uncropped.crop.reset();
        whole = Geometry(sheet, uncropped);
        region = *view.crop;
        if (!whole->error.empty()) {
            return whole;
        }
    }
    if (whole) {
        if (whole->pending) {
            auto part = *whole;
            part.low = region.Low();
            part.high = region.High();
            return std::make_shared<const ViewGeometry>(std::move(part));
        }
        std::ostringstream text;
        text.precision(12);
        text << "part " << whole.get() << ' ' << region.round << ' ' << region.from.u << ' ' << region.from.v << ' ' << region.to.u << ' ' << region.to.v;
        key = text.str();
    } else {
        if (view.kind == ViewKind::Section) {
            cuts.half = Cut{Add(Mul(parent->frame.right, view.cutFrom.u), Mul(parent->frame.up, view.cutFrom.v)),
                      TowardViewer(view.frame)};
            if (!view.cutBends.empty()) {
                cuts.half->bent = BentCut{parent->frame, CutLineOf(view), Unit(Project(parent->frame, TowardViewer(view.frame))), IsUnfolded(view)};
            }
        }
        cuts.breakOuts = view.breakOuts;
        if (cuts.half || !cuts.breakOuts.empty()) {
            cuts.whole = {view.whole.begin(), view.whole.end()};
        }
        for (const auto& slice : view.slices) {
            const View* source = FindView(sheet, slice.source);
            if (!source || Distance(slice.from, slice.to) < kSame) {
                continue;
            }
            const Vec2 along = Unit(Sub(slice.to, slice.from));
            const Vec3 line = Add(Mul(source->frame.right, along.u), Mul(source->frame.up, along.v));
            cuts.slices.push_back({Add(Mul(source->frame.right, slice.from.u), Mul(source->frame.up, slice.from.v)),
                                   Unit(Cross(line, TowardViewer(source->frame)))});
        }
        if (view.slices.empty()) {
            for (const auto& overlay : view.overlays) {
                const auto& parts = impl_->PartsOf(overlay, ArrangementOf(sheet, view), chosen);
                cuts.overlays.push_back(parts.shapes);
                overlayError = parts.error.empty() ? overlayError : parts.error;
            }
        }
        key = std::to_string(ArrangementOf(sheet, view)) + ' ' + Key(view.frame, cuts) + Impl::KeyOf(chosen);
        if (view.shaded && AreViewsKept()) {
            key += " shaded"; // One from before can have no faces.
        }
    }
    std::unique_lock lock(impl_->mutex);
    if (const auto it = impl_->known.find(key); it != impl_->known.end()) {
        return it->second;
    }
    if (whole) {
        auto part = std::make_shared<const ViewGeometry>(Clip(*whole, region));
        impl_->faces[part.get()] = impl_->faces[whole.get()];
        return impl_->known[key] = std::move(part);
    }
    impl_->Work(lock, key, [key, frame = view.frame, cuts, overlayError, chosen, needsFaces = view.shaded, arrangement = ArrangementOf(sheet, view)](Impl& impl) {
        std::vector<ShadedShape> faces;
        ViewGeometry found;
        try {
            found = impl.Arranged(arrangement, chosen, frame, cuts, needsFaces, faces);
        } catch (const std::exception& failure) {
            found = {};
            found.error = std::string("This view could not be drawn: ") + failure.what();
        }
        found.overlayError = overlayError;
        const bool isTrue = !cuts.half || !cuts.half->bent || !cuts.half->bent->unfolds;
        if (arrangement == 0 && isTrue && cuts.slices.empty() && found.error.empty()) { // Exploded parts are not where their sizes are.
            AddSizes(impl.dimensions, [&](const ModelDimension& size) { return impl.IsSizeOf(size, chosen); }, frame, found);
        }
        return [&impl, key, faces = std::move(faces), done = std::make_shared<const ViewGeometry>(std::move(found))]() mutable {
            if (impl.known.contains(key)) {
                return; // Asked for again after a stop
            }
            impl.faces[done.get()] = std::move(faces);
            impl.known[key] = std::move(done);
        };
    });
    const auto it = impl_->known.find(key);
    return it != impl_->known.end() ? it->second : impl_->Placeholder(view.frame, chosen);
}

std::shared_ptr<const Raster> Model::Shading(const Sheet& sheet, const View& view) const {
    if (!impl_->sources.empty()) {
        const auto it = impl_->sources.find(SourceOf(sheet, view));
        return it != impl_->sources.end() && it->second.model ? it->second.model->Shading(sheet, view) : nullptr;
    }
    const auto geometry = Geometry(sheet, view);
    if (geometry->pending || !geometry->error.empty()) {
        return nullptr;
    }
    std::unique_lock lock(impl_->mutex);
    const auto faces = impl_->faces.find(geometry.get());
    if (faces == impl_->faces.end() || faces->second.empty()) {
        return nullptr;
    }
    std::ostringstream text;
    text.precision(12);
    text << "shaded " << geometry.get() << ' ' << view.scale;
    for (const bool upright : {true, false}) {
        for (const auto& part : BreaksOf(view, upright)) {
            text << ' ' << upright << ' ' << part.from << ' ' << part.to;
        }
    }
    const std::string key = text.str();
    if (const auto it = impl_->shaded.find(key); it != impl_->shaded.end()) {
        return it->second;
    }
    impl_->Work(lock, key, [key, view, geometry, shapes = faces->second](Impl& impl) {
        std::shared_ptr<const Raster> done;
        try {
            done = std::make_shared<const Raster>(Shade(shapes, view, *geometry));
        } catch (const std::exception&) {
            done = std::make_shared<const Raster>(); // Its lines are still there.
        }
        return [&impl, key, done = std::move(done)]() mutable {
            constexpr std::size_t kMost = 24; // Every scale that a view had is a picture of its own.
            if (impl.shaded.size() > kMost) {
                impl.shaded.clear();
            }
            impl.shaded[key] = std::move(done);
        };
    });
    const auto it = impl_->shaded.find(key);
    return it != impl_->shaded.end() ? it->second : nullptr;
}

} // namespace spark3d::drawing
