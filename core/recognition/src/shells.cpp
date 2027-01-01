#include "closing.hpp"
#include "face_graph.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "size_rule.hpp"
#include "steps.hpp"

#include <BRepTools.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <vector>

namespace spark3d::recognition {

namespace {

constexpr double kEvenWall = 1.0e-3; // How much a wall may differ, in mm. Files round freely formed walls

/// The faces that the loop of a flat face leads to, or none when they come out anywhere else.
std::set<int> FacesBehind(const FaceGraph& graph, int rim, const TopoDS_Wire& loop) {
    const ShapeMap own = SubShapes(loop, TopAbs_EDGE);
    std::vector<int> open;
    std::set<int> outside;
    for (const int e : graph.Face(rim).edges) {
        const int next = graph.Edge(e).Other(rim);
        if (own.Contains(graph.Edge(e).edge)) {
            if (!graph.Edge(e).convex) {
                return {}; // Something rises there.
            }
            open.push_back(next);
        } else {
            outside.insert(next);
        }
    }
    std::set<int> found;
    while (!open.empty()) {
        const int face = open.back();
        open.pop_back();
        if (face == rim || !found.insert(face).second) {
            continue;
        }
        if (outside.contains(face)) {
            return {};
        }
        for (const int e : graph.Face(face).edges) {
            open.push_back(graph.Edge(e).Other(face));
        }
    }
    return found;
}

/// The thickness of the wall between these faces and the rest, when it is the same everywhere.
std::optional<double> EvenWall(const FaceGraph& graph, int rim, const std::set<int>& inner, double allowed) {
    std::vector<TopoDS_Shape> outer;
    for (int f = 0; f < graph.Count(); ++f) {
        if (f != rim && !inner.contains(f)) {
            outer.push_back(graph.Face(f).face);
        }
    }
    if (outer.empty()) {
        return std::nullopt;
    }
    const SurfaceDistance distance(MakeGroup(outer));
    double wall = 0.0;
    for (const int f : inner) {
        const double here = distance.From(graph.Face(f).middle);
        if (here < 1.0e-3 || (wall > 0.0 && std::abs(here - wall) > allowed)) {
            return std::nullopt;
        }
        // Flat and round walls are exact, so they say more about the thickness than others.
        if (wall <= 0.0 || graph.Face(f).type <= GeomAbs_Cylinder) {
            wall = here;
        }
    }
    return wall > 0.0 ? std::optional(wall) : std::nullopt;
}

/// The face of `body` at a point.
std::optional<int> FaceAt(const TopoDS_Shape& body, const gp_Pnt& at, const gp_Dir& normal) {
    const FaceGraph graph(body);
    for (int f = 0; f < graph.Count(); ++f) {
        const GraphFace& face = graph.Face(f);
        if (face.type == GeomAbs_Plane && face.normal.Dot(normal) > 1.0 - 1.0e-9 && DistanceToSurface(at, face.face) < 1.0e-4) {
            return f;
        }
    }
    return std::nullopt;
}

std::optional<Peeled> HollowOf(const TopoDS_Shape& part, const FaceGraph& graph, int rim, const TopoDS_Wire& loop, double slack) {
    const std::set<int> inner = FacesBehind(graph, rim, loop);
    // One that has a single wall all around is a hole.
    if (inner.empty() || std::none_of(inner.begin(), inner.end(), [&](int f) { return graph.Face(f).type != GeomAbs_Cylinder; })) {
        return std::nullopt;
    }
    const auto wall = EvenWall(graph, rim, inner, kEvenWall + 2.0 * slack);
    if (!wall) {
        return std::nullopt;
    }
    const TopoDS_Shape whole = ClosedWithout(graph, inner);
    if (whole.IsNull()) {
        return std::nullopt;
    }
    ShellStep step;
    step.at = PointOn(TopoDS::Edge(SubShapes(loop, TopAbs_EDGE).FindKey(1)), 0.5);
    step.normal = graph.Face(rim).normal;
    step.wall = Clean(*wall);
    const auto open = FaceAt(whole, step.at, step.normal);
    if (!open) {
        return std::nullopt;
    }
    const auto again = kernel::KernelAdapter::HollowSolid(kernel::FromOcctShape(whole), {*open}, -step.wall);
    double freeForm = 0.0;
    for (const int f : inner) {
        freeForm += graph.Face(f).type >= GeomAbs_BezierSurface ? graph.Face(f).area : 0.0;
    }
    // Such walls come out a little different each time.
    step.apart = 2.0 * kEvenWall * freeForm;
    if (!again || !AreSame(kernel::OcctShape(again.value), part, (0.05 * kEvenWall + slack) * AreaOf(part) + step.apart)) {
        return std::nullopt;
    }
    return Peeled{{step, VolumeOf(part), part}, whole};
}

} // namespace

std::vector<Peeled> PeelShells(const TopoDS_Shape& part, const Deadline& deadline, double slack) {
    const FaceGraph graph(part);
    for (int f = 0; f < graph.Count(); ++f) {
        const TopoDS_Face& face = graph.Face(f).face;
        if (graph.Face(f).type != GeomAbs_Plane || SubShapes(face, TopAbs_WIRE).Extent() != 2) {
            continue;
        }
        const TopoDS_Wire outer = BRepTools::OuterWire(face);
        for (TopExp_Explorer it(face, TopAbs_WIRE); it.More() && !deadline.Passed(); it.Next()) {
            const TopoDS_Wire loop = TopoDS::Wire(it.Current());
            if (loop.IsSame(outer)) {
                continue;
            }
            if (auto found = Try(std::optional<Peeled>(), [&] { return HollowOf(part, graph, f, loop, slack); })) {
                return {std::move(*found)};
            }
        }
    }
    return {};
}

} // namespace spark3d::recognition
