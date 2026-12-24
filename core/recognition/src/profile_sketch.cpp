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
#include <cmath>
#include <map>
#include <optional>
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
constexpr double kSameEnd = 1.0e-4; // Other programs leave gaps like this between the curves of an outline.
constexpr std::size_t kMostCurves = 80; // More would keep the solver busy for a long time.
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
    Dimensioner(const SketchData& data, int axisU, int axisV)
        : editor_(data), original_(data), axisU_(axisU), axisV_(axisV) {}

    SketchData Run() {
        AddAll(Directions());
        AddAll(Tangents());
        Diameters();
        const bool small = original_.curves.size() <= kMostCurves && original_.points.size() <= 2 * kMostCurves;
        if (small) {
            Lengths();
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

private:
    const Vec2& At(int point) const { return document::FindPoint(original_, point)->at; }

    /// Adds them in one go, or one by one if some do not fit.
    void AddAll(const std::vector<SketchConstraint>& all) {
        if (all.empty()) {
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
        for (const auto& c : all) {
            editor_.TryConstrain(c);
        }
    }

    std::vector<SketchConstraint> Directions() const {
        std::vector<SketchConstraint> out;
        for (const auto& c : original_.curves) {
            if (c.kind != SketchCurveKind::Line || c.fixed) {
                continue;
            }
            const Vec2& a = At(c.points[0]);
            const Vec2& b = At(c.points[1]);
            if (std::abs(a.v - b.v) < kSamePoint) {
                out.push_back(Relation(SketchConstraintKind::Horizontal, {}, {c.id}));
            } else if (std::abs(a.u - b.u) < kSamePoint) {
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
                return std::abs(RadiusOf(*other) - RadiusOf(c)) < kSamePoint;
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

    /// Ties a point to the axes of the sketch.
    void Locate(int point) {
        const Vec2 at = At(point);
        for (const auto& [axis, distance] : {std::pair(axisV_, at.u), std::pair(axisU_, at.v)}) {
            if (Done()) {
                return;
            }
            editor_.TryConstrain(std::abs(distance) < kSamePoint
                                     ? Relation(SketchConstraintKind::PointOnCurve, {point}, {axis})
                                     : Relation(SketchConstraintKind::PointLineDistance, {point}, {axis}, std::abs(distance)));
        }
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
        if (!corners.empty()) {
            Locate(corners.front()); // Places the whole outline.
        }
        for (const auto& c : original_.curves) {
            if (c.kind == SketchCurveKind::Line && !c.fixed && !c.construction && !Done()) {
                editor_.TryConstrain(
                    Relation(SketchConstraintKind::Distance, c.points, {}, Distance(At(c.points[0]), At(c.points[1]))));
            }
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

ProfileSketch::ProfileSketch(const kernel::Plane3& plane)
    : plane_(plane) {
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

void ProfileSketch::AddFaces(const TopoDS_Shape& faces) {
    const ShapeMap edges = SubShapes(faces, TopAbs_EDGE);
    for (const bool round : {true, false}) { // Arcs first, because they decide where their ends are.
        for (int i = 1; i <= edges.Extent(); ++i) {
            const TopoDS_Edge edge = TopoDS::Edge(edges.FindKey(i));
            if ((BRepAdaptor_Curve(edge).GetType() == GeomAbs_Circle) == round) {
                AddEdge(edge);
            }
        }
    }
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
    return Dimensioner(data_, axisU_, axisV_).Run();
}

} // namespace spark3d::recognition
