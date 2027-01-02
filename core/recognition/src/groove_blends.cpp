// Roundings along grooves in turned bodies, such as the grips of a knob.
#include "face_graph.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "steps.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Tool.hxx>
#include <ElCLib.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Lin.hxx>
#include <gp_Torus.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <vector>

namespace spark3d::recognition {

namespace {

constexpr double kTurn = 2.0 * std::numbers::pi;
constexpr double kOnAxis = 1.0e-4;
constexpr double kOff = 1.0e-3; // How far a freely formed rounding in a file may be off, in mm

bool IsOnAxis(const GraphFace& face, const gp_Lin& axis) {
    const bool isTurned = face.type == GeomAbs_Cylinder || face.type == GeomAbs_Cone || face.type == GeomAbs_Torus;
    return (isTurned && AreParallel(face.axis, axis.Direction()) && axis.Distance(face.center) < kOnAxis) ||
           (face.type == GeomAbs_Sphere && axis.Distance(face.center) < kOnAxis);
}

/// The axis that most of the turned faces share.
std::optional<gp_Ax1> MainAxis(const FaceGraph& graph) {
    std::optional<gp_Ax1> best;
    double most = 0.0;
    for (const auto& face : graph.faces) {
        if (face.type != GeomAbs_Cylinder && face.type != GeomAbs_Cone && face.type != GeomAbs_Torus) {
            continue;
        }
        const gp_Ax1 axis(face.center, face.axis);
        double area = 0.0;
        for (const auto& other : graph.faces) {
            area += IsOnAxis(other, gp_Lin(axis)) ? other.area : 0.0;
        }
        if (area > most) {
            most = area;
            best = axis;
        }
    }
    return best;
}

/// The walls of the grooves, and the roundings along them.
struct Grooves {
    std::vector<int> walls;
    std::set<int> blends;
    double radius = 0.0; // Of the roundings
};

std::optional<Grooves> GroovesIn(const FaceGraph& graph, const gp_Ax1& axis) {
    Grooves out;
    const gp_Lin line(axis);
    for (int i = 0; i < graph.Count(); ++i) {
        const GraphFace& wall = graph.Face(i);
        if (wall.type != GeomAbs_Cylinder || !wall.concave || !AreParallel(wall.axis, axis.Direction()) || line.Distance(wall.center) < kOnAxis) {
            continue;
        }
        std::set<int> beside;
        bool hasFreeForm = false;
        for (const int e : wall.edges) {
            if (!graph.Edge(e).smooth) {
                continue;
            }
            const int other = graph.Edge(e).Other(i);
            const GraphFace& blend = graph.Face(other);
            const bool isFreeForm = blend.type >= GeomAbs_BezierSurface;
            const bool isRound = blend.type == GeomAbs_Cylinder && !blend.concave && AreParallel(blend.axis, axis.Direction());
            if (isRound && out.radius > 0.0 && std::abs(out.radius - blend.radius) > 1.0e-4) {
                return std::nullopt;
            }
            out.radius = isRound ? blend.radius : out.radius;
            hasFreeForm = hasFreeForm || isFreeForm;
            if (isFreeForm || isRound) {
                beside.insert(other);
            }
        }
        if (hasFreeForm) {
            out.walls.push_back(i);
            out.blends.insert(beside.begin(), beside.end());
        }
    }
    return out.walls.empty() || out.radius <= 0.0 ? std::nullopt : std::optional(out);
}

/// The widest space around the axis between the grooves with their roundings.
struct Space {
    double middle = 0.0;
    double width = 0.0;
};
Space WidestSpace(const FaceGraph& graph, const Grooves& grooves, const gp_Ax2& axes) {
    std::vector<double> angles;
    const auto look = [&](int face) {
        for (const int e : graph.Face(face).edges) {
            for (int i = 0; i <= 10; ++i) {
                const gp_Vec from(axes.Location(), PointOn(graph.Edge(e).edge, 0.1 * i));
                angles.push_back(std::atan2(from.Dot(gp_Vec(axes.YDirection())), from.Dot(gp_Vec(axes.XDirection()))));
            }
        }
    };
    std::for_each(grooves.walls.begin(), grooves.walls.end(), look);
    std::for_each(grooves.blends.begin(), grooves.blends.end(), look);
    std::sort(angles.begin(), angles.end());
    Space out;
    for (std::size_t i = 0; i < angles.size(); ++i) {
        const double next = i + 1 < angles.size() ? angles[i + 1] : angles[0] + kTurn;
        if (next - angles[i] > out.width) {
            out = {0.5 * (next + angles[i]), next - angles[i]};
        }
    }
    return out;
}

/// The same outline on the circles of the part's own round faces. Those that a section leaves are a little off.
TopoDS_Face OnOwnCircles(const TopoDS_Face& outline, const FaceGraph& graph, const gp_Ax2& axes, const gp_Dir& outwards) {
    const gp_Lin line(axes.Axis());
    const gp_Dir across = gp_Dir(axes.Direction()).Crossed(outwards);
    BRepBuilderAPI_MakeWire border;
    for (BRepTools_WireExplorer it(BRepTools::OuterWire(outline), outline); it.More(); it.Next()) {
        const TopoDS_Edge& edge = it.Current();
        const gp_Pnt start = BRep_Tool::Pnt(TopExp::FirstVertex(edge, true)), end = BRep_Tool::Pnt(TopExp::LastVertex(edge, true)), middle = PointOn(edge, 0.5);
        std::optional<gp_Circ> circle;
        for (const auto& face : graph.faces) {
            if ((face.type != GeomAbs_Torus && face.type != GeomAbs_Sphere) || !IsOnAxis(face, line)) {
                continue;
            }
            const double away = face.type == GeomAbs_Torus ? BRepAdaptor_Surface(face.face, false).Torus().MajorRadius() : 0.0;
            for (const double side : {away, -away}) {
                const gp_Circ own(gp_Ax2(face.center.Translated(gp_Vec(outwards) * side), across), face.radius);
                if (std::max({own.Distance(start), own.Distance(middle), own.Distance(end)}) < 1.0e-5) {
                    circle = own;
                }
            }
        }
        if (!circle) {
            border.Add(edge);
            continue;
        }
        const double first = ElCLib::Parameter(*circle, start), last = ElCLib::InPeriod(ElCLib::Parameter(*circle, end), first, first + kTurn);
        const double half = ElCLib::InPeriod(ElCLib::Parameter(*circle, middle), first, first + kTurn);
        border.Add(half < last ? BRepBuilderAPI_MakeEdge(*circle, first, last).Edge() : BRepBuilderAPI_MakeEdge(*circle, last, first + kTurn).Edge());
    }
    return border.IsDone() ? BRepBuilderAPI_MakeFace(border.Wire(), true).Face() : outline;
}

/// The outline that was turned, in a half plane where no groove is. `axes` stands at the foot of the part.
std::optional<TopoDS_Face> OutlineOf(const TopoDS_Shape& part, const FaceGraph& graph, const Grooves& grooves, const gp_Ax2& axes, double height) {
    constexpr double kOver = 1.0;
    const Space space = WidestSpace(graph, grooves, axes);
    const double outside = SizeOf(part);
    // A section right through the seam of a round face can come out empty, so there is more than one try.
    for (const double aside : {0.0, 0.2, -0.3}) {
        const double angle = space.middle + aside * space.width;
        const gp_Vec outwards = gp_Vec(axes.XDirection()) * std::cos(angle) + gp_Vec(axes.YDirection()) * std::sin(angle);
        const auto at = [&](double radius, double h) { return axes.Location().Translated(outwards * radius + gp_Vec(axes.Direction()) * h); };
        BRepBuilderAPI_MakePolygon border(at(0.0, -kOver), at(outside, -kOver), at(outside, height + kOver), at(0.0, height + kOver), true);
        const TopoDS_Shape section = SectionWith(part, BRepBuilderAPI_MakeFace(border.Wire(), true).Face());
        const ShapeMap pieces = section.IsNull() ? ShapeMap() : SubShapes(section, TopAbs_FACE);
        if (pieces.Extent() == 1) {
            return OnOwnCircles(TopoDS::Face(pieces.FindKey(1)), graph, axes, gp_Dir(outwards));
        }
    }
    return std::nullopt;
}

/// The part before its grooves were rounded, and before they were cut.
struct Sharp {
    TopoDS_Shape grooved;
    TopoDS_Shape turned;
    PrismStep cut;
};

/// Holes and pockets have to be off the part already.
std::optional<Sharp> WithSharpGrooves(const TopoDS_Shape& part, const FaceGraph& graph, const Grooves& grooves, const gp_Ax1& axis) {
    gp_Ax2 axes(axis.Location(), axis.Direction());
    const Extent along = ExtentAlong(part, axis.Direction());
    axes.SetLocation(axis.Location().Translated(gp_Vec(axis.Direction()) * (along.low - Along(axis.Direction(), axis.Location()))));

    const auto profile = OutlineOf(part, graph, grooves, axes, along.Length());
    if (!profile) {
        return std::nullopt;
    }
    Sharp out;
    out.turned = Tidy(BRepPrimAPI_MakeRevol(*profile, axes.Axis()).Shape());

    std::vector<TopoDS_Shape> circles;
    for (const int wall : grooves.walls) {
        const GraphFace& face = graph.Face(wall);
        const double down = Along(axes.Direction(), axes.Location()) - Along(axes.Direction(), face.center);
        const gp_Circ circle(gp_Ax2(face.center.Translated(gp_Vec(axes.Direction()) * down), axes.Direction(), axes.XDirection()), face.radius);
        circles.push_back(BRepBuilderAPI_MakeFace(BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(circle).Edge()).Wire(), true).Face());
    }
    out.cut.profile = MakeGroup(circles);
    out.cut.direction = axes.Direction();
    out.cut.length = along.Length();
    out.cut.op = kernel::BooleanOp::Cut;
    out.cut.through = true;
    out.grooved = out.turned.IsNull() ? TopoDS_Shape() : Tidy(Cut(out.turned, Extruded(out.cut.profile, out.cut.direction, out.cut.length)));
    return out.grooved.IsNull() ? std::nullopt : std::optional(out);
}

/// The sharp edges along the walls of the grooves.
std::vector<int> EdgesAlong(const FaceGraph& sharp, const FaceGraph& graph, const Grooves& grooves) {
    std::vector<int> out;
    for (int e = 0; e < static_cast<int>(sharp.edges.size()); ++e) {
        const GraphEdge& edge = sharp.Edge(e);
        if (edge.smooth || !edge.convex || edge.faces[1] < 0) {
            continue;
        }
        const bool isAlong = std::any_of(grooves.walls.begin(), grooves.walls.end(), [&](int w) {
            const GraphFace& wall = graph.Face(w);
            return std::any_of(std::begin(edge.faces), std::end(edge.faces), [&](int f) {
                const GraphFace& face = sharp.Face(f);
                return face.type == GeomAbs_Cylinder && std::abs(face.radius - wall.radius) < kOnAxis && AreParallel(face.axis, wall.axis) &&
                       gp_Lin(gp_Ax1(wall.center, wall.axis)).Distance(face.center) < kOnAxis;
            });
        });
        if (isAlong) {
            out.push_back(e);
        }
    }
    return out;
}

} // namespace

std::vector<Peeled> PeelGrooveBlends(const TopoDS_Shape& part, const Deadline& /*deadline*/, double slack) {
    const FaceGraph graph(part);
    if (slack > 0.0 || std::none_of(graph.faces.begin(), graph.faces.end(), [](const auto& f) { return f.type >= GeomAbs_BezierSurface; })) {
        return {};
    }
    return Try(std::vector<Peeled>(), [&]() -> std::vector<Peeled> {
        const auto axis = MainAxis(graph);
        const auto grooves = axis ? GroovesIn(graph, *axis) : std::nullopt;
        if (!grooves) {
            return {};
        }
        const auto sharp = WithSharpGrooves(part, graph, *grooves, *axis);
        if (!sharp) {
            return {};
        }
        const TopoDS_Shape& rest = sharp->grooved;
        const std::vector<int> edges = EdgesAlong(FaceGraph(rest), graph, *grooves);
        if (edges.empty()) {
            return {};
        }
        BlendStep blend;
        blend.size = grooves->radius;
        const auto again = kernel::KernelAdapter::FilletEdges(kernel::FromOcctShape(rest), kernel::FilletSpec{edges, grooves->radius, 0.0, false});
        const double area = std::accumulate(grooves->blends.begin(), grooves->blends.end(), 0.0, [&](double sum, int f) { return sum + graph.Face(f).area; });
        blend.apart = kOff * area;
        if (!again || !AreSame(part, kernel::OcctShape(again.value), blend.apart)) {
            return {};
        }
        const ShapeMap all = SubShapes(rest, TopAbs_EDGE);
        std::transform(edges.begin(), edges.end(), std::back_inserter(blend.edges), [&](int e) { return TopoDS::Edge(all.FindKey(e + 1)); });
        return {Peeled{{blend, VolumeOf(part), part}, rest}, Peeled{{sharp->cut, VolumeOf(rest), rest}, sharp->turned}};
    });
}

} // namespace spark3d::recognition
