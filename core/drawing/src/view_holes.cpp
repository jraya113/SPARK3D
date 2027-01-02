#include "view_parts.hpp"

#include "bent_section.hpp"
#include "spark3d/drawing/feature_notes.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "thread_lines.hpp"
#include "vec.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace spark3d::drawing::detail {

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

namespace {

/// Finds the center lines of a view
class CenterLines {
public:
    CenterLines(const TopoDS_Shape& shape, const Frame& frame, const DrawnLines& lines, ViewGeometry& out,
                const std::function<bool(const CenterLine&)>& isWanted)
        : shape_(shape), frame_(frame), lines_(lines), out_(out), isWanted_(isWanted) {}

    void Run();

private:
    struct Span {
        Vec2 origin;
        Vec2 along;
        double low;
        double high;
        bool hidden;
        double radius;
    };

    struct Wall {
        GeomAbs_SurfaceType type;
        double radius;
        double low;
        double high;
        double turn;
        gp_Ax1 axis;
    };

    void ReadFace(int i);

    const TopoDS_Shape& shape_;
    const Frame& frame_;
    const DrawnLines& lines_;
    ViewGeometry& out_;
    const std::function<bool(const CenterLine&)>& isWanted_;
    Vec3 toward_;
    std::vector<Span> spans_;
    std::vector<Wall> walls_;
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces_;
    std::size_t next_ = 0;
};

void CenterLines::Run() {
    toward_ = TowardViewer(frame_);
    TopExp::MapShapes(shape_, TopAbs_FACE, faces_);
    for (int i = 1; i <= faces_.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces_.FindKey(i)));
        const auto type = surface.GetType();
        if (type == GeomAbs_Cylinder || type == GeomAbs_Cone) {
            const bool isRound = type == GeomAbs_Cylinder;
            walls_.push_back({type, isRound ? surface.Cylinder().Radius() : surface.Cone().RefRadius(), surface.FirstVParameter(),
                              surface.LastVParameter(), surface.LastUParameter() - surface.FirstUParameter(),
                              isRound ? surface.Cylinder().Axis() : surface.Cone().Axis()});
        }
    }
    for (int i = 1; i <= faces_.Extent(); ++i) {
        ReadFace(i);
    }
    for (const auto& span : spans_) {
        const CenterLine line{Add(span.origin, Mul(span.along, span.low)), Add(span.origin, Mul(span.along, span.high)),
                              span.hidden, span.radius};
        const bool drawn = std::any_of(out_.centerLines.begin(), out_.centerLines.end(), [&](const CenterLine& other) {
            return (Distance(other.from, line.from) < kSame && Distance(other.to, line.to) < kSame) ||
                   (Distance(other.from, line.to) < kSame && Distance(other.to, line.from) < kSame);
        });
        if (!drawn && (!isWanted_ || isWanted_(line))) {
            out_.centerLines.push_back(line);
        }
    }
}

void CenterLines::ReadFace(int i) {
    const BRepAdaptor_Surface surface(TopoDS::Face(faces_.FindKey(i)));
    const bool isCone = surface.GetType() == GeomAbs_Cone;
    if (surface.GetType() != GeomAbs_Cylinder && !isCone) {
        return;
    }
    const Wall& wall = walls_[next_++];
    const gp_Ax1& axis = wall.axis;
    const Vec3 direction = From(axis.Direction());
    if (std::abs(Dot(direction, toward_)) > 1.0e-6) {
        return;
    }
    // A fillet covers a quarter turn, a hole at least half of one. A cut can leave two pieces of that half, and
    // a little less than half when its line was not drawn exactly through the middle.
    constexpr double kNearlyHalf = kPi - 0.1;
    double turn = wall.turn;
    for (std::size_t k = 0; k < walls_.size() && turn < kNearlyHalf; ++k) {
        const Wall& other = walls_[k];
        const bool isSame = &other != &wall && other.type == wall.type && std::abs(other.radius - wall.radius) < kSame &&
                            std::abs(other.low - wall.low) < kSame && std::abs(other.high - wall.high) < kSame &&
                            other.axis.Location().Distance(wall.axis.Location()) < kSame &&
                            other.axis.Direction().IsEqual(wall.axis.Direction(), 1.0e-9);
        turn += isSame ? other.turn : 0.0;
    }
    if (turn < kNearlyHalf) {
        return;
    }
    const double slope = isCone ? std::cos(surface.Cone().SemiAngle()) : 1.0;
    const Vec2 origin = Project(frame_, From(axis.Location()));
    const Vec2 along = Unit(Project(frame_, direction));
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
            visible = visible || lines_.On(at, false, slack);
            hidden = hidden || lines_.On(at, true, slack);
        }
    }
    if (!visible && !hidden) {
        return;
    }
    Span span{origin, along, std::min(from, to), std::max(from, to), !visible, largest};
    // Joins what lies on one axis, such as a hole and its counterbore.
    const auto same = std::find_if(spans_.begin(), spans_.end(), [&](const Span& other) {
        return other.hidden == span.hidden && std::abs(Cross(other.along, span.along)) < 1.0e-6 &&
               std::abs(Cross(Sub(span.origin, other.origin), other.along)) < kSame;
    });
    if (same == spans_.end()) {
        spans_.push_back(span);
        return;
    }
    same->radius = std::max(same->radius, span.radius);
    for (const double end : {span.low, span.high}) {
        const double there = Dot(Sub(Add(span.origin, Mul(span.along, end)), same->origin), same->along);
        same->low = std::min(same->low, there);
        same->high = std::max(same->high, there);
    }
}

} // namespace

/// Center lines of the round faces that are seen from the side.
void AddCenterLines(const TopoDS_Shape& shape, const Frame& frame, const DrawnLines& lines, ViewGeometry& out,
                    const std::function<bool(const CenterLine&)>& isWanted) {
    CenterLines(shape, frame, lines, out, isWanted).Run();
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
        double angle; // Of the whole cone, in degrees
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
        const Wall wall{std::min(a, b), std::max(a, b), std::max(radiusAt(from), radiusAt(to)), surface.LastUParameter() - surface.FirstUParameter(), isCone,
                        isCone ? 2.0 * std::abs(surface.Cone().SemiAngle()) * 180.0 / kPi : 0.0};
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
                hole.sinkAngle = 2.0 * wall.radius > hole.sinkDiameter ? wall.angle : hole.sinkAngle;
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

} // namespace spark3d::drawing::detail

namespace spark3d::drawing {

std::vector<Hole> HolesOf(const kernel::Shape& body, const std::vector<ModelThread>& threads, const Frame& frame) {
    ViewGeometry out;
    if (!body.IsNull()) {
        const auto& shape = kernel::OcctShape(body);
        detail::AddHoles(shape, frame, out);
        detail::AddThreads({{}, shape, {}, {}, detail::PlacedThreads(shape, threads)}, frame, out, 0);
    }
    return std::move(out.holes);
}

} // namespace spark3d::drawing

namespace spark3d::drawing::detail {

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

} // namespace spark3d::drawing::detail
