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
#include <utility>
#include <variant>
#include <vector>

namespace spark3d::recognition {

namespace {

constexpr std::size_t kMostAdditions = 60; // Ribs, posts and so on in one hollow body
constexpr double kEvenWall = 1.0e-3; // How much a wall may differ, in mm. Files round freely formed walls

/// The faces that the loop of a flat face leads to, or none when they come out anywhere else. Also none when
/// something rises at the loop, unless `mayRise`.
std::set<int> FacesBehind(const FaceGraph& graph, int rim, const TopoDS_Wire& loop, bool mayRise = false) {
    const ShapeMap own = SubShapes(loop, TopAbs_EDGE);
    std::vector<int> open;
    std::set<int> outside;
    for (const int e : graph.Face(rim).edges) {
        const int next = graph.Edge(e).Other(rim);
        if (own.Contains(graph.Edge(e).edge)) {
            if (!graph.Edge(e).convex && !mayRise) {
                return {};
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

/// A hollow body with something inside or on its rim, such as ribs, posts and lips.
struct Furnished {
    ShellStep shell;
    TopoDS_Shape whole;
    TopoDS_Shape empty; // Only hollowed out
    std::vector<Step> more; // Makes the part from the empty one
};

/// The thickness that most of the inner sides have to the outside. None when they have little in common, or when no
/// floor has it: then it is a pocket.
std::optional<double> UsualWall(const FaceGraph& graph, int rim, const std::set<int>& inner) {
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
    std::vector<std::pair<double, double>> walls; // Thickness and area
    std::vector<double> floors;
    double all = 0.0;
    for (const int f : inner) {
        const GraphFace& face = graph.Face(f);
        const double here = distance.From(face.middle);
        if (face.type == GeomAbs_Plane && AreParallel(face.normal, graph.Face(rim).normal)) {
            floors.push_back(here);
            continue;
        }
        all += face.area;
        const auto same = std::find_if(walls.begin(), walls.end(), [&](const auto& w) { return std::abs(w.first - here) <= kEvenWall; });
        if (same != walls.end()) {
            same->second += face.area;
        } else {
            walls.emplace_back(here, face.area);
        }
    }
    const auto best = std::max_element(walls.begin(), walls.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    if (best == walls.end() || best->first < 1.0e-3 || best->second < 0.3 * all) {
        return std::nullopt;
    }
    const bool hasFloor = std::any_of(floors.begin(), floors.end(), [&](double floor) { return std::abs(floor - best->first) <= kEvenWall; });
    return hasFloor ? std::optional(best->first) : std::nullopt;
}

/// Steps that add or cut off the solids in `difference`, or none when one of them isn't made of plain extrusions.
std::optional<std::vector<Step>> StepsFor(const TopoDS_Shape& difference, kernel::BooleanOp op, const gp_Dir& up, const Deadline& deadline) {
    std::vector<Step> steps;
    for (const auto& solid : SolidsIn(difference)) {
        if (VolumeOf(solid) < kEvenWall * AreaOf(solid)) {
            continue; // Only the skin between faces that almost touch
        }
        auto explained = ExplainBase(Tidy(solid), deadline);
        if (explained.empty() || steps.size() + explained.size() > kMostAdditions) {
            return std::nullopt;
        }
        for (auto& step : explained) {
            auto* prism = std::get_if<PrismStep>(&step.what);
            if (prism == nullptr || prism->op != kernel::BooleanOp::Fuse || !AreParallel(prism->direction, up)) {
                return std::nullopt;
            }
            prism->op = op;
            steps.push_back(std::move(step));
        }
    }
    return steps;
}

std::optional<Furnished> FurnishedHollow(const TopoDS_Shape& part, const FaceGraph& graph, int rim, const TopoDS_Wire& loop, const Deadline& deadline) {
    const std::set<int> inner = FacesBehind(graph, rim, loop, true);
    if (std::none_of(inner.begin(), inner.end(), [&](int f) {
            const GraphFace& face = graph.Face(f);
            return face.type != GeomAbs_Cylinder && !(face.type == GeomAbs_Plane && AreParallel(face.normal, graph.Face(rim).normal));
        })) {
        return std::nullopt; // Round holes and posts
    }
    const auto wall = UsualWall(graph, rim, inner);
    const TopoDS_Shape whole = wall ? ClosedWithout(graph, inner) : TopoDS_Shape();
    if (whole.IsNull()) {
        return std::nullopt;
    }
    Furnished out;
    out.whole = whole;
    out.shell.at = PointOn(TopoDS::Edge(SubShapes(loop, TopAbs_EDGE).FindKey(1)), 0.5);
    out.shell.normal = graph.Face(rim).normal;
    out.shell.wall = Clean(*wall);
    const auto open = FaceAt(whole, out.shell.at, out.shell.normal);
    const auto made = open ? kernel::KernelAdapter::HollowSolid(kernel::FromOcctShape(whole), {*open}, -out.shell.wall)
                           : kernel::Result<kernel::Shape>::Failure("");
    if (!made) {
        return std::nullopt;
    }
    out.empty = kernel::OcctShape(made.value);
    auto more = StepsFor(Cut(part, out.empty), kernel::BooleanOp::Fuse, out.shell.normal, deadline);
    auto less = more ? StepsFor(Cut(out.empty, part), kernel::BooleanOp::Cut, out.shell.normal, deadline) : std::nullopt;
    if (!less || more->size() + less->size() == 0) {
        return std::nullopt;
    }
    out.more = std::move(*more);
    std::move(less->begin(), less->end(), std::back_inserter(out.more));
    TopoDS_Shape current = out.empty;
    for (auto& step : out.more) {
        const auto& prism = std::get<PrismStep>(step.what);
        current = Tidy(prism.op == kernel::BooleanOp::Fuse ? Fuse(current, SolidOf(prism)) : Cut(current, SolidOf(prism)));
        if (current.IsNull()) {
            return std::nullopt;
        }
        step.volume = VolumeOf(current);
        step.result = current;
    }
    return AreSame(current, part, 0.05 * kEvenWall * AreaOf(part)) ? std::optional(std::move(out)) : std::nullopt;
}

/// Calls `look` with every flat face that has an inner loop, and with that loop.
template <typename Look>
void ForEachRim(const FaceGraph& graph, const Deadline& deadline, const Look& look) {
    for (int f = 0; f < graph.Count(); ++f) {
        const TopoDS_Face& face = graph.Face(f).face;
        if (graph.Face(f).type != GeomAbs_Plane || SubShapes(face, TopAbs_WIRE).Extent() != 2) {
            continue;
        }
        const TopoDS_Wire outer = BRepTools::OuterWire(face);
        for (TopExp_Explorer it(face, TopAbs_WIRE); it.More() && !deadline.Passed(); it.Next()) {
            const TopoDS_Wire loop = TopoDS::Wire(it.Current());
            if (!loop.IsSame(outer) && look(f, loop)) {
                return;
            }
        }
    }
}

} // namespace

std::vector<Peeled> PeelFurnishedShells(const TopoDS_Shape& part, const Deadline& deadline, double slack) {
    if (slack > 0.0) {
        return {}; // Measured walls are never even enough.
    }
    const FaceGraph graph(part);
    std::optional<Furnished> best;
    ForEachRim(graph, deadline, [&](int rim, const TopoDS_Wire& loop) {
        auto found = Try(std::optional<Furnished>(), [&] { return FurnishedHollow(part, graph, rim, loop, deadline); });
        if (found && (!best || found->more.size() < best->more.size())) {
            best = std::move(found);
        }
        return false;
    });
    std::vector<Peeled> out;
    if (best) {
        const Step shell{best->shell, VolumeOf(best->empty), best->empty};
        for (std::size_t i = best->more.size(); i-- > 0;) {
            out.push_back({best->more[i], i > 0 ? best->more[i - 1].result : best->empty});
        }
        out.push_back({shell, best->whole});
    }
    return out;
}

std::vector<Peeled> PeelShells(const TopoDS_Shape& part, const Deadline& deadline, double slack) {
    const FaceGraph graph(part);
    std::vector<Peeled> out;
    ForEachRim(graph, deadline, [&](int rim, const TopoDS_Wire& loop) {
        if (auto found = Try(std::optional<Peeled>(), [&] { return HollowOf(part, graph, rim, loop, slack); })) {
            out.push_back(std::move(*found));
        }
        return !out.empty();
    });
    return out;
}

} // namespace spark3d::recognition
