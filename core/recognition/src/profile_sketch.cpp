#include "profile_sketch.hpp"

#include "spark3d/sketch/sketch_editor.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_QuasiUniformAbscissa.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Circ.hxx>
#include <gp_Elips.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::recognition {

namespace {

using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;
using document::SketchData;
using kernel::SketchCurveKind;
using kernel::Vec2;

constexpr double kSamePoint = 1.0e-5;
constexpr double kSameDirection = 1.0e-4; // Across a line. Clean and the circles move its ends by up to half of this.
constexpr std::size_t kMostCurves = 80; // More would keep the solver busy for a long time.
constexpr std::size_t kManyAlike = 4;
constexpr int kSplinePoints = 40;

double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

SketchConstraint Relation(SketchConstraintKind kind, std::vector<int> points, std::vector<int> curves,
                          double value = 0.0) {
    SketchConstraint c;
    c.kind = kind;
    c.points = std::move(points);
    c.curves = std::move(curves);
    c.value = value;
    return c;
}

/// Adds dimensions until nothing can move any more.
class Dimensioner {
public:
    Dimensioner(const SketchData& data, int axisU, int axisV, const SizeRule& rule)
        : editor_(data), original_(data), axisU_(axisU), axisV_(axisV), rule_(rule), near_(std::max(kSamePoint, rule.slack)) {}

    SketchData Run() {
        const bool small = original_.curves.size() <= kMostCurves && original_.points.size() <= 2 * kMostCurves;
        if (small) {
            Mirrors();
        }
        AddAll(Directions());
        AddAll(Tangents());
        Diameters();
        if (small) {
            Widths();
            Lengths();
        }
        if (rule_.slack > 0.0) {
            RoundSizes();
            return editor_.Data();
        }
        // The solver moves points by tiny amounts. The original places already fit.
        SketchData out = editor_.Data();
        for (auto& p : out.points) {
            if (const auto* before = document::FindPoint(original_, p.id)) {
                p.at = before->at;
            }
        }
        for (auto& c : out.curves) {
            if (const auto* before = document::FindCurve(original_, c.id)) {
                c.radius = before->radius;
            }
        }
        return out;
    }

    /// How far the farthest point has moved from where it was measured.
    [[nodiscard]] double Moved() const {
        double most = 0.0;
        for (const auto& p : editor_.Data().points) {
            if (const auto* before = document::FindPoint(original_, p.id)) {
                most = std::max(most, Distance(p.at, before->at));
            }
        }
        for (const auto& c : editor_.Data().curves) {
            if (const auto* before = document::FindCurve(original_, c.id)) {
                most = std::max(most, std::abs(c.radius - before->radius));
            }
        }
        return most;
    }

private:
    /// All at once, or one by one if they contradict each other.
    void RoundSizes() {
        SketchData trial = editor_.Data();
        std::vector<std::pair<int, double>> wanted;
        for (auto& c : trial.constraints) {
            if (!document::IsDimension(c.kind) || c.driven || c.kind == SketchConstraintKind::Angle) {
                continue;
            }
            // Half of a diameter moves the curve.
            const double value = c.kind == SketchConstraintKind::Diameter ? SizeRule{2.0 * rule_.slack, rule_.steps}.Round(c.value) : rule_.Round(c.value);
            if (value != c.value && value > 0.0) {
                wanted.emplace_back(c.id, value);
                c.value = value;
            }
        }
        if (wanted.empty()) {
            return;
        }
        if (sketch::SolveConstraints(trial).empty()) {
            sketch::SketchEditor next(trial);
            if (next.Status().status == sketch::SolveStatus::Okay) {
                editor_ = std::move(next);
                return;
            }
        }
        for (const auto& [id, value] : wanted) {
            static_cast<void>(editor_.SetDimension(id, value)); // One that does not fit stays as it was measured.
        }
    }

    const Vec2& At(int point) const { return document::FindPoint(original_, point)->at; }

    /// Adds them in one go, or in ever smaller parts to leave out the ones that do not fit.
    void AddAll(const std::vector<SketchConstraint>& all) {
        if (all.size() < 2) {
            for (const auto& c : all) {
                editor_.TryConstrain(c);
            }
            return;
        }
        SketchData trial = editor_.Data();
        for (auto c : all) {
            c.id = trial.nextId++;
            trial.constraints.push_back(std::move(c));
        }
        sketch::SketchEditor next(trial);
        if (next.Status().status == sketch::SolveStatus::Okay) {
            editor_ = std::move(next);
            return;
        }
        const auto middle = all.begin() + static_cast<std::ptrdiff_t>(all.size() / 2);
        AddAll({all.begin(), middle});
        AddAll({middle, all.end()});
    }

    std::vector<SketchConstraint> Directions() const {
        std::vector<SketchConstraint> out;
        std::set<std::pair<int, int>> seen; // The axis may lie on a line of the outline. Twice, the solver counts too few ways to move.
        for (const auto& c : original_.curves) {
            if (c.kind != SketchCurveKind::Line || c.fixed || !seen.insert(std::minmax(c.points[0], c.points[1])).second) {
                continue;
            }
            const Vec2& a = At(c.points[0]);
            const Vec2& b = At(c.points[1]);
            if (std::abs(a.v - b.v) < kSameDirection && std::abs(a.u - b.u) > kSameDirection) {
                out.push_back(Relation(SketchConstraintKind::Horizontal, {}, {c.id}));
            } else if (std::abs(a.u - b.u) < kSameDirection && std::abs(a.v - b.v) > kSameDirection) {
                out.push_back(Relation(SketchConstraintKind::Vertical, {}, {c.id}));
            }
        }
        return out;
    }

    /// The direction of a curve at one of its ends.
    std::optional<Vec2> DirectionAt(const SketchCurve& c, int point) const {
        Vec2 d{};
        if (c.kind == SketchCurveKind::Line) {
            d = {At(c.points[1]).u - At(c.points[0]).u, At(c.points[1]).v - At(c.points[0]).v};
        } else if (c.kind == SketchCurveKind::Arc) {
            d = {-(At(point).v - At(c.points[0]).v), At(point).u - At(c.points[0]).u};
        } else {
            return std::nullopt;
        }
        const double length = std::hypot(d.u, d.v);
        return length > 0.0 ? std::optional(Vec2{d.u / length, d.v / length}) : std::nullopt;
    }

    std::vector<SketchConstraint> Tangents() const {
        std::vector<SketchConstraint> out;
        std::map<int, std::vector<const SketchCurve*>> meeting;
        for (const auto& c : original_.curves) {
            if (c.fixed || (c.kind != SketchCurveKind::Line && c.kind != SketchCurveKind::Arc)) {
                continue;
            }
            for (std::size_t i = c.kind == SketchCurveKind::Arc ? 1 : 0; i < c.points.size(); ++i) {
                meeting[c.points[i]].push_back(&c);
            }
        }
        for (const auto& [point, curves] : meeting) {
            if (curves.size() != 2 ||
                (curves[0]->kind == SketchCurveKind::Line && curves[1]->kind == SketchCurveKind::Line)) {
                continue;
            }
            const auto a = DirectionAt(*curves[0], point);
            const auto b = DirectionAt(*curves[1], point);
            if (a && b && std::abs(a->u * b->v - a->v * b->u) < 1.0e-6) {
                out.push_back(Relation(SketchConstraintKind::Tangent, {}, {curves[0]->id, curves[1]->id}));
            }
        }
        return out;
    }

    double RadiusOf(const SketchCurve& c) const {
        return c.kind == SketchCurveKind::Arc ? Distance(At(c.points[0]), At(c.points[1])) : c.radius;
    }

    void Diameters() {
        std::vector<SketchConstraint> all;
        std::vector<const SketchCurve*> leaders; // The first of each radius carries the dimension.
        for (const auto& c : original_.curves) {
            if (c.fixed || (c.kind != SketchCurveKind::Circle && c.kind != SketchCurveKind::Arc)) {
                continue;
            }
            const auto same = std::find_if(leaders.begin(), leaders.end(), [&](const auto* other) {
                return std::abs(RadiusOf(*other) - RadiusOf(c)) < near_;
            });
            if (same != leaders.end()) {
                all.push_back(Relation(SketchConstraintKind::Equal, {}, {(*same)->id, c.id}));
            } else {
                leaders.push_back(&c);
                all.push_back(Relation(SketchConstraintKind::Diameter, {}, {c.id}, 2.0 * RadiusOf(c)));
            }
        }
        AddAll(all);
    }

    [[nodiscard]] bool Done() const { return editor_.Status().dof == 0; }

    /// Two halves that are mirror images stay so.
    void Mirrors() {
        for (const bool upright : {true, false}) {
            const auto partners = PartnersAcross(upright);
            if (partners.empty()) {
                continue;
            }
            const int axis = upright ? axisV_ : axisU_;
            const auto across = [&](int point) { return upright ? At(point).u : At(point).v; };
            std::vector<SketchConstraint> relations;
            for (const auto& [point, partner] : partners) {
                if (point == partner) {
                    relations.push_back(Relation(SketchConstraintKind::PointOnCurve, {point}, {axis}));
                } else if (across(point) > 0.0) {
                    relations.push_back(Relation(SketchConstraintKind::Symmetric, {point, partner}, {axis}));
                }
            }
            AddAll(relations); // Between lines across both axes, some follow from the others.
        }
    }

    /// Two equal halves get their whole width as one size.
    void Widths() {
        for (const bool upright : {true, false}) {
            const auto partners = PartnersAcross(upright);
            const auto across = [&](int point) { return upright ? At(point).u : At(point).v; };
            const auto found = std::max_element(partners.begin(), partners.end(), [&](const auto& a, const auto& b) { return across(a.first) < across(b.first); });
            if (found == partners.end()) {
                continue;
            }
            const int widest = found->first;
            if (across(widest) > near_ && !Done()) {
                editor_.TryConstrain(Relation(upright ? SketchConstraintKind::HorizontalDistance : SketchConstraintKind::VerticalDistance,
                                              {partners.at(widest), widest}, {}, 2.0 * across(widest)));
            }
        }
    }

    /// The mirror image of every point across an axis of the sketch. Empty when one has none.
    [[nodiscard]] std::map<int, int> PartnersAcross(bool upright) const {
        std::map<int, int> out;
        for (const auto& p : original_.points) {
            if (p.fixed) {
                continue;
            }
            const Vec2 image = upright ? Vec2{-p.at.u, p.at.v} : Vec2{p.at.u, -p.at.v};
            const auto partner = std::find_if(original_.points.begin(), original_.points.end(), [&](const auto& other) {
                return !other.fixed && Distance(other.at, image) < near_;
            });
            if (partner == original_.points.end()) {
                return {};
            }
            out[p.id] = partner->id;
        }
        return out;
    }

    /// 0 for a distance that is a round number of the coarsest kind, and more for others
    [[nodiscard]] std::size_t Roundness(double distance) const {
        const auto at = std::find_if(rule_.steps.begin(), rule_.steps.end(), [&](double step) {
            return std::abs(std::remainder(distance, step)) <= rule_.slack;
        });
        return rule_.slack > 0.0 ? static_cast<std::size_t>(at - rule_.steps.begin()) : 0;
    }

    /// A point on an axis of the sketch stays there.
    void KeepOnAxes(int point) {
        for (const auto& [axis, isUpright] : {std::pair(axisV_, true), std::pair(axisU_, false)}) {
            const auto distance = [this, upright = isUpright](int of) { return std::abs(upright ? At(of).u : At(of).v); };
            if (distance(point) >= near_ || Done()) {
                continue;
            }
            // A line along the axis brings its other end along. Held twice, the solver counts too few ways to move.
            const bool isHeld = std::any_of(original_.curves.begin(), original_.curves.end(), [&, on = axis](const SketchCurve& c) {
                if (c.kind != SketchCurveKind::Line || c.fixed || (c.points[0] != point && c.points[1] != point)) {
                    return false;
                }
                const int other = c.points[0] == point ? c.points[1] : c.points[0];
                return distance(other) < near_ && held_.contains({on, other});
            });
            if (isHeld || editor_.TryConstrain(Relation(SketchConstraintKind::PointOnCurve, {point}, {axis}))) {
                held_.insert({axis, point});
            }
        }
    }

    /// Ties a point to the axes of the sketch.
    void Locate(int point) {
        const Vec2 at = At(point);
        std::array places{std::pair(axisV_, at.u), std::pair(axisU_, at.v)};
        if (Roundness(at.v) < Roundness(at.u)) { // The other one often follows from it.
            std::swap(places[0], places[1]);
        }
        for (const auto& [axis, distance] : places) {
            if (Done()) {
                return;
            }
            editor_.TryConstrain(std::abs(distance) < near_
                                     ? Relation(SketchConstraintKind::PointOnCurve, {point}, {axis})
                                     : Relation(SketchConstraintKind::PointLineDistance, {point}, {axis}, std::abs(distance)));
        }
    }

    /// Whether a line runs from one that lies level to one that stands upright.
    [[nodiscard]] bool IsBevel(const SketchCurve& line) const {
        const auto runsInto = [&](int point, bool level) {
            return std::any_of(original_.curves.begin(), original_.curves.end(), [&](const SketchCurve& c) {
                if (c.id == line.id || c.fixed || c.kind != SketchCurveKind::Line || (c.points[0] != point && c.points[1] != point)) {
                    return false;
                }
                const Vec2 a = At(c.points[0]), b = At(c.points[1]);
                return std::abs(level ? a.v - b.v : a.u - b.u) < kSamePoint;
            });
        };
        return (runsInto(line.points[0], true) && runsInto(line.points[1], false)) ||
               (runsInto(line.points[0], false) && runsInto(line.points[1], true));
    }

    /// The parallel lines with the same length, such as those of cooling fins. With only a few it may be a coincidence.
    [[nodiscard]] std::vector<int> LinesLike(const SketchCurve& line) const {
        const auto reach = [&](const SketchCurve& c) {
            const Vec2 a = At(c.points[0]), b = At(c.points[1]);
            return Vec2{b.u - a.u, b.v - a.v};
        };
        const Vec2 wanted = reach(line);
        std::vector<int> out;
        for (const auto& c : original_.curves) {
            if (c.kind != SketchCurveKind::Line || c.fixed || c.construction) {
                continue;
            }
            const Vec2 is = reach(c);
            if (Distance(is, wanted) < near_ || Distance(is, {-wanted.u, -wanted.v}) < near_) {
                out.push_back(c.id);
            }
        }
        return out;
    }

    void Lengths() {
        std::vector<int> centers;
        std::vector<int> corners;
        for (const auto& c : original_.curves) {
            if (c.fixed || c.points.empty()) {
                continue;
            }
            const bool round = c.kind == SketchCurveKind::Circle || c.kind == SketchCurveKind::Arc;
            if (round) {
                centers.push_back(c.points[0]);
            }
            corners.insert(corners.end(), c.points.begin() + (round ? 1 : 0), c.points.end());
        }
        if (rule_.slack > 0.0) { // The centers are what someone measured, and the corners follow from them.
            std::for_each(centers.begin(), centers.end(), [this](int point) { Locate(point); });
        }
        if (!corners.empty()) {
            Locate(corners.front()); // Places the whole outline.
        }
        for (const auto& c : original_.curves) {
            if (rule_.slack == 0.0 && c.construction && !c.fixed) { // What the outline turns around
                std::for_each(c.points.begin(), c.points.end(), [this](int point) { KeepOnAxes(point); });
            }
        }
        for (const auto& c : original_.curves) {
            if (c.kind == SketchCurveKind::Line && !c.fixed && !c.construction && !Done()) {
                const auto isOnArc = [&](int point) {
                    return std::any_of(original_.curves.begin(), original_.curves.end(), [point](const auto& other) {
                        return other.kind == SketchCurveKind::Arc && (other.points[1] == point || other.points[2] == point);
                    });
                };
                if (rule_.slack > 0.0 && isOnArc(c.points[0]) && isOnArc(c.points[1])) {
                    continue; // Its length follows from the arcs, and would say little about where it is.
                }
                const Vec2 a = At(c.points[0]), b = At(c.points[1]);
                if (std::abs(a.u - b.u) > near_ && std::abs(a.v - b.v) > near_ && (rule_.slack > 0.0 || IsBevel(c))) {
                    // Of a bevel, the two sides are round numbers, not its length. They also let it move as a whole.
                    editor_.TryConstrain(Relation(SketchConstraintKind::HorizontalDistance, c.points, {}, std::abs(a.u - b.u)));
                    editor_.TryConstrain(Relation(SketchConstraintKind::VerticalDistance, c.points, {}, std::abs(a.v - b.v)));
                    continue;
                }
                const auto like = LinesLike(c);
                if (like.size() >= kManyAlike && like.front() != c.id) {
                    editor_.TryConstrain(Relation(SketchConstraintKind::Equal, {}, {like.front(), c.id}));
                    continue;
                }
                editor_.TryConstrain(
                    Relation(SketchConstraintKind::Distance, c.points, {}, Distance(At(c.points[0]), At(c.points[1]))));
            }
        }
        if (rule_.slack == 0.0) { // Otherwise the centers of arcs could hold the outline, and a new size would move it away from there.
            std::for_each(corners.begin(), corners.end(), [this](int point) { KeepOnAxes(point); });
        }
        std::vector<int> marks;
        for (const auto& p : original_.points) {
            marks.push_back(p.id);
        }
        for (const auto* group : {&centers, &corners, &marks}) {
            for (const int point : *group) {
                if (Done()) {
                    return;
                }
                if (!document::FindPoint(original_, point)->fixed) {
                    Locate(point);
                }
            }
        }
    }

    sketch::SketchEditor editor_;
    SketchData original_;
    int axisU_;
    int axisV_;
    SizeRule rule_;
    double near_;
    std::set<std::pair<int, int>> held_; // Each an axis and a point on it
};

} // namespace

double Clean(double value) {
    const auto near = [&](double grid, double tolerance) {
        const double rounded = std::round(value / grid) * grid;
        return std::abs(rounded - value) < tolerance ? std::optional(rounded) : std::nullopt;
    };
    if (const auto round = near(1.0e-3, 5.0e-5)) {
        return *round;
    }
    return near(1.0e-5, 5.0e-7).value_or(value);
}

double SizeRule::Round(double value, bool isPlace) const {
    if (slack > 0.0) {
        for (const double step : steps) {
            const double rounded = std::round(value / step) * step;
            if (std::abs(rounded - value) <= slack && (rounded != 0.0 || isPlace)) {
                return rounded == 0.0 ? 0.0 : Clean(rounded); // Never -0
            }
        }
    }
    return Clean(value);
}

ProfileSketch::ProfileSketch(const kernel::Plane3& plane, SizeRule rule)
    : plane_(plane), rule_(std::move(rule)) {
    const auto line = [&](const Vec2& end) {
        data_.points.push_back({data_.nextId++, end, true});
        const int id = AddCurve(SketchCurveKind::Line, {1, data_.points.back().id});
        data_.curves.back().fixed = true;
        data_.curves.back().construction = true;
        return id;
    };
    data_.points.push_back({data_.nextId++, {}, true});
    axisU_ = line({10.0, 0.0});
    axisV_ = line({0.0, 10.0});
}

Vec2 ProfileSketch::InPlane(const gp_Pnt& p) const {
    const auto& o = plane_.origin;
    const auto& n = plane_.normal;
    const auto& x = plane_.xDir;
    const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    const kernel::Vec3 d{p.X() - o.x, p.Y() - o.y, p.Z() - o.z};
    return {Clean(d.x * x.x + d.y * x.y + d.z * x.z), Clean(d.x * y.x + d.y * y.y + d.z * y.z)};
}

int ProfileSketch::PointAt(const Vec2& at) {
    for (const auto& p : data_.points) {
        if (!p.fixed && Distance(p.at, at) < kSameEnd) {
            return p.id;
        }
    }
    data_.points.push_back({data_.nextId++, at, false});
    return data_.points.back().id;
}

int ProfileSketch::AddCurve(SketchCurveKind kind, std::vector<int> points, double radius) {
    SketchCurve curve;
    curve.id = data_.nextId++;
    curve.kind = kind;
    curve.points = std::move(points);
    curve.radius = radius;
    data_.curves.push_back(std::move(curve));
    return data_.curves.back().id;
}

int ProfileSketch::AddEdge(const TopoDS_Edge& edge) {
    const BRepAdaptor_Curve curve(edge);
    // Edges that meet share a vertex, even where their curves miss each other by a little.
    const auto placeOf = [&](const TopoDS_Vertex& vertex, double parameter) {
        const gp_Pnt at = curve.Value(parameter);
        return InPlane(vertex.IsNull() || BRep_Tool::Pnt(vertex).Distance(at) > 1.0e-3 ? at : BRep_Tool::Pnt(vertex));
    };
    const TopoDS_Edge forward = TopoDS::Edge(edge.Oriented(TopAbs_FORWARD));
    const Vec2 start = placeOf(TopExp::FirstVertex(forward), curve.FirstParameter());
    const Vec2 end = placeOf(TopExp::LastVertex(forward), curve.LastParameter());
    const bool closed = Distance(start, end) < kSameEnd;
    const auto normal = gp_Dir(plane_.normal.x, plane_.normal.y, plane_.normal.z);
    switch (curve.GetType()) {
    case GeomAbs_Line:
        return AddCurve(SketchCurveKind::Line, {PointAt(start), PointAt(end)});
    case GeomAbs_Circle: {
        const gp_Circ circle = curve.Circle();
        const Vec2 middle = InPlane(circle.Location());
        const int center = PointAt(middle);
        // The ends go exactly on the circle, so that the arc fits closely against round faces.
        const auto onCircle = [&](const Vec2& p) {
            const double scale = Clean(circle.Radius()) / Distance(p, middle);
            return Vec2{middle.u + (p.u - middle.u) * scale, middle.v + (p.v - middle.v) * scale};
        };
        if (closed) {
            return AddCurve(SketchCurveKind::Circle, {center}, Clean(circle.Radius()));
        }
        if (circle.Axis().Direction().Dot(normal) > 0.0) {
            return AddCurve(SketchCurveKind::Arc, {center, PointAt(onCircle(start)), PointAt(onCircle(end))});
        }
        return AddCurve(SketchCurveKind::Arc, {center, PointAt(onCircle(end)), PointAt(onCircle(start))});
    }
    case GeomAbs_Ellipse:
        if (closed) {
            const gp_Elips ellipse = curve.Ellipse();
            const gp_Pnt tip = ellipse.Location().Translated(gp_Vec(ellipse.XAxis().Direction()) * ellipse.MajorRadius());
            return AddCurve(SketchCurveKind::Ellipse, {PointAt(InPlane(ellipse.Location())), PointAt(InPlane(tip))},
                            Clean(ellipse.MinorRadius()));
        }
        break;
    default: break;
    }
    // Any other curve becomes a spline through points on it.
    const GCPnts_QuasiUniformAbscissa places(curve, kSplinePoints + 1);
    std::vector<int> through;
    for (int i = 1; i <= places.NbPoints(); ++i) {
        through.push_back(PointAt(i == 1                   ? start
                                  : i == places.NbPoints() ? end
                                                           : InPlane(curve.Value(places.Parameter(i)))));
    }
    return AddCurve(SketchCurveKind::Spline, std::move(through));
}

int ProfileSketch::Draw(const TopoDS_Edge& edge, bool construction) {
    const int id = AddEdge(edge);
    data_.curves.back().construction = construction;
    return id;
}

void ProfileSketch::AddMark(const gp_Pnt& at) {
    PointAt(InPlane(at));
}

int ProfileSketch::AddAxis(const gp_Ax1& axis, double length) {
    const int start = PointAt(InPlane(axis.Location()));
    const int end = PointAt(InPlane(axis.Location().Translated(gp_Vec(axis.Direction()) * length)));
    const int id = AddCurve(SketchCurveKind::Line, {start, end});
    data_.curves.back().construction = true;
    return id;
}

SketchData ProfileSketch::Finish() const {
    if (rule_.slack > 0.0) {
        Dimensioner rounded(data_, axisU_, axisV_, rule_);
        auto out = rounded.Run();
        if (rounded.Moved() < 4.0 * rule_.slack) {
            return out;
        }
    }
    return Dimensioner(data_, axisU_, axisV_, {}).Run();
}

} // namespace spark3d::recognition
