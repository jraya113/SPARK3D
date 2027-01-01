#include "closing.hpp"
#include "face_graph.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "steps.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>
#include <gp_Torus.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <set>

namespace spark3d::recognition {

namespace {

constexpr double kSame = 1.0e-4;

/// Round faces of one radius that follow each other, like the outside or the bore of a pipe.
struct Pipe {
    std::set<int> faces;
    std::vector<TopoDS_Edge> path; // In order
    gp_Pnt start;
    gp_Dir along;  // At the start
    gp_Dir across; // Normal of the plane that the path lies in
    double radius = 0.0;
};

/// The circle across a pipe where one of its faces ends.
struct Ring {
    gp_Pnt center;
    int next = -1; // The face on the other side
    bool smooth = false;
};

bool IsPipeFace(const GraphFace& face, double radius, bool concave) {
    return (face.type == GeomAbs_Cylinder || face.type == GeomAbs_Torus) && face.closed == (face.type == GeomAbs_Cylinder) &&
           (face.type == GeomAbs_Cylinder || face.angle > 2.0 * std::numbers::pi - 1.0e-6) &&
           face.concave == concave && std::abs(face.radius - radius) < kSame;
}

std::vector<Ring> RingsOf(const FaceGraph& graph, int face, double radius) {
    std::vector<Ring> out;
    for (const int e : graph.Face(face).edges) {
        const GraphEdge& edge = graph.Edge(e);
        if (edge.type != GeomAbs_Circle || std::abs(edge.radius - radius) > kSame) {
            return {};
        }
        // The seams of two faces can divide the circle between them.
        const auto same = std::find_if(out.begin(), out.end(), [&](const Ring& ring) {
            return !edge.closed && ring.next == edge.Other(face) && ring.center.Distance(edge.center) < kSame;
        });
        if (same == out.end()) {
            out.push_back({edge.center, edge.Other(face), edge.smooth});
        } else {
            same->smooth = same->smooth && edge.smooth;
        }
    }
    return out;
}

/// The middle line of one face, from one ring to the other.
std::optional<TopoDS_Edge> MiddleLine(const GraphFace& face, const gp_Pnt& from, const gp_Pnt& to) {
    if (face.type == GeomAbs_Cylinder) {
        return BRepBuilderAPI_MakeEdge(from, to).Edge();
    }
    const gp_Torus torus = BRepAdaptor_Surface(face.face).Torus();
    const gp_Vec axis(torus.Axis().Direction());
    gp_Vec side(torus.Location(), face.middle);
    side -= axis * side.Dot(axis);
    if (side.Magnitude() < kSame) {
        return std::nullopt;
    }
    const gp_Pnt middle = torus.Location().Translated(side.Normalized() * torus.MajorRadius());
    const GC_MakeArcOfCircle arc(from, middle, to);
    return arc.IsDone() ? std::optional(BRepBuilderAPI_MakeEdge(arc.Value()).Edge()) : std::nullopt;
}

/// The pipe that begins at the ring `first` of a face, or nothing when it has no bend or does not stay in a plane.
std::optional<Pipe> PipeFrom(const FaceGraph& graph, int face, const Ring& first) {
    Pipe out;
    out.radius = graph.Face(face).radius;
    out.start = first.center;
    const bool concave = graph.Face(face).concave;
    std::optional<gp_Dir> across;
    gp_Pnt at = first.center;
    int before = first.next;
    for (int current = face; IsPipeFace(graph.Face(current), out.radius, concave);) {
        const GraphFace& here = graph.Face(current);
        const auto rings = RingsOf(graph, current, out.radius);
        if (rings.size() != 2 || !out.faces.insert(current).second) {
            return std::nullopt;
        }
        const bool isFirst = rings[0].center.Distance(at) < kSame && rings[0].next == before;
        const Ring& end = rings[isFirst ? 1 : 0];
        if (here.type == GeomAbs_Torus) {
            if (across && !AreParallel(*across, here.axis)) {
                return std::nullopt; // The path leaves its plane.
            }
            across = here.axis;
        }
        const auto line = MiddleLine(here, at, end.center);
        if (!line) {
            return std::nullopt;
        }
        out.path.push_back(*line);
        at = end.center;
        before = current;
        current = end.next;
        if (!end.smooth) {
            break;
        }
    }
    if (!across || out.path.empty()) {
        return std::nullopt;
    }
    gp_Pnt start;
    gp_Vec along;
    const BRepAdaptor_Curve curve(out.path.front());
    const bool forward = curve.Value(curve.FirstParameter()).Distance(out.start) < kSame;
    curve.D1(forward ? curve.FirstParameter() : curve.LastParameter(), start, along);
    out.along = gp_Dir(forward ? along : along.Reversed());
    out.across = *across;
    return out;
}

/// All pipes with bends, either the hollow or the solid ones.
std::vector<Pipe> PipesIn(const FaceGraph& graph, bool concave) {
    std::vector<Pipe> out;
    std::set<int> known;
    for (int f = 0; f < graph.Count(); ++f) {
        if (known.contains(f) || !IsPipeFace(graph.Face(f), graph.Face(f).radius, concave)) {
            continue;
        }
        for (const auto& ring : RingsOf(graph, f, graph.Face(f).radius)) {
            if (ring.smooth && IsPipeFace(graph.Face(ring.next), graph.Face(f).radius, concave)) {
                continue; // Not where it begins
            }
            if (auto pipe = PipeFrom(graph, f, ring)) {
                known.insert(pipe->faces.begin(), pipe->faces.end());
                out.push_back(std::move(*pipe));
                break;
            }
        }
    }
    return out;
}

SweepStep StepOf(const Pipe& pipe, kernel::BooleanOp op) {
    SweepStep step;
    step.path = pipe.path;
    step.start = pipe.start;
    step.along = pipe.along;
    step.across = pipe.across;
    step.radius = pipe.radius;
    step.op = op;
    return step;
}

} // namespace

TopoDS_Shape SolidOf(const SweepStep& step) {
    return Try(TopoDS_Shape(), [&]() -> TopoDS_Shape {
        const gp_Circ circle(gp_Ax2(step.start, step.along), step.radius);
        const TopoDS_Edge ring = BRepBuilderAPI_MakeEdge(circle).Edge();
        const TopoDS_Face disc = BRepBuilderAPI_MakeFace(BRepBuilderAPI_MakeWire(ring).Wire(), true).Face();
        BRepBuilderAPI_MakeWire path;
        for (const auto& edge : step.path) {
            path.Add(edge);
        }
        const auto swept = kernel::SweepFaces(kernel::FromOcctShape(disc), kernel::FromOcctShape(path.Shape()), kernel::SweepOrientation::FollowPath);
        return swept ? kernel::OcctShape(swept.value) : TopoDS_Shape();
    });
}

std::vector<SweepStep> SweepsIn(const FaceGraph& graph) {
    std::vector<SweepStep> out;
    for (const auto& pipe : PipesIn(graph, false)) {
        out.push_back(StepOf(pipe, kernel::BooleanOp::Fuse));
    }
    return out;
}

std::vector<Peeled> PeelBores(const TopoDS_Shape& part, const Deadline& deadline, double slack) {
    const FaceGraph graph(part);
    for (const auto& bore : PipesIn(graph, true)) {
        if (deadline.Passed()) {
            break;
        }
        const TopoDS_Shape whole = ClosedWithout(graph, bore.faces);
        const SweepStep step = StepOf(bore, kernel::BooleanOp::Cut);
        if (!whole.IsNull() && AreSame(Cut(whole, SolidOf(step)), part, slack * AreaOf(part))) {
            return {{{step, VolumeOf(part), part}, whole}};
        }
    }
    return {};
}

} // namespace spark3d::recognition
