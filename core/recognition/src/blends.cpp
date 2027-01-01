#include "face_graph.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "steps.hpp"

#include <TopoDS.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>

namespace spark3d::recognition {

namespace {

using kernel::KernelAdapter;

/// Faces that came from one rounding or bevelling command.
struct Candidate {
    bool chamfer = false;
    double size = 0.0;
    double secondSize = 0.0;
    std::vector<int> faces;
    bool atFreeForm = false; // Beside a freely formed face that is no blend itself
};

bool SameSize(double a, double b) {
    return std::abs(a - b) <= 1.0e-4 * std::max(a, b);
}

/// The radius when the face looks like the rounding of an edge.
std::optional<double> FilletRadius(const FaceGraph& graph, int index) {
    const GraphFace& face = graph.Face(index);
    // Half a tube is the end of a slot: the faces beside it are parallel and never meet.
    constexpr double kLargestTurn = 0.97 * std::numbers::pi;
    if (face.angle > kLargestTurn) {
        return std::nullopt;
    }
    if (face.type != GeomAbs_Cylinder && face.type != GeomAbs_Torus) {
        return std::nullopt;
    }
    // Both long sides must be smooth, and not just two pieces of the same side.
    const GraphEdge* side = nullptr;
    for (const int e : face.edges) {
        const GraphEdge& edge = graph.Edge(e);
        const auto wanted = face.type == GeomAbs_Cylinder ? GeomAbs_Line : GeomAbs_Circle;
        if (!edge.smooth || edge.type != wanted || !AreParallel(edge.direction, face.axis)) {
            continue;
        }
        if (side == nullptr) {
            side = &edge;
            continue;
        }
        const double apart = wanted == GeomAbs_Line
                                 ? gp_Vec(side->middle, edge.middle).Crossed(gp_Vec(face.axis)).Magnitude()
                                 : std::hypot(side->radius - edge.radius, side->center.Distance(edge.center));
        if (apart > 0.05 * face.radius * std::min(face.angle, 1.0)) {
            return face.radius;
        }
    }
    return std::nullopt;
}

/// The lengths cut off the two faces when the face looks like the bevel of an edge.
std::optional<std::pair<double, double>> ChamferSize(const FaceGraph& graph, int index) {
    const GraphFace& face = graph.Face(index);
    if (face.type != GeomAbs_Plane && face.type != GeomAbs_Cone) {
        return std::nullopt;
    }
    // The two longest edges run along the bevelled edge.
    std::vector<int> edges = face.edges;
    std::sort(edges.begin(), edges.end(), [&](int a, int b) { return graph.Edge(a).length > graph.Edge(b).length; });
    if (edges.size() < 2) {
        return std::nullopt;
    }
    const auto check = [&](const GraphEdge& a, const GraphEdge& b) -> std::optional<std::pair<double, double>> {
        const int first = a.Other(index);
        const int second = b.Other(index);
        if (first == second || a.smooth || b.smooth || a.convex != b.convex || a.type != b.type) {
            return std::nullopt;
        }
        double width = 0.0;
        if (face.type == GeomAbs_Plane) {
            if (a.type != GeomAbs_Line || !AreParallel(a.direction, b.direction)) {
                return std::nullopt;
            }
            width = gp_Vec(a.middle, b.middle).Crossed(gp_Vec(a.direction)).Magnitude();
        } else {
            if (a.type != GeomAbs_Circle || !AreParallel(a.direction, face.axis) || !AreParallel(b.direction, face.axis)) {
                return std::nullopt;
            }
            width = std::hypot(a.radius - b.radius, a.center.Distance(b.center));
            // The bevel at the mouth of a hole belongs to the hole.
            for (const int side : {first, second}) {
                const GraphFace& other = graph.Face(side);
                if (other.type == GeomAbs_Cylinder && other.concave && other.closed) {
                    return std::nullopt;
                }
            }
        }
        const GraphFace& one = graph.Face(first);
        const GraphFace& two = graph.Face(second);
        // Anything as large as the faces beside it is a face of its own, like the side of a hexagon.
        if (face.area > 0.5 * std::min(one.area, two.area) || width <= 0.0) {
            return std::nullopt;
        }
        const double apart = std::abs(a.NormalOf(first).Dot(b.NormalOf(second)));
        const double turnOne = std::acos(std::clamp(a.NormalOf(index).Dot(a.NormalOf(first)), -1.0, 1.0));
        const double turnTwo = std::acos(std::clamp(b.NormalOf(index).Dot(b.NormalOf(second)), -1.0, 1.0));
        if (apart > 0.02 && std::abs(turnOne - turnTwo) > 1.0e-3) {
            return std::nullopt; // A slanted face between faces that do not form a square corner
        }
        const double whole = std::sin(turnOne + turnTwo);
        if (whole < 0.1) {
            return std::nullopt;
        }
        return std::pair(width * std::sin(turnTwo) / whole, width * std::sin(turnOne) / whole);
    };
    for (std::size_t i = 0; i < std::min<std::size_t>(edges.size(), 3); ++i) {
        for (std::size_t j = i + 1; j < std::min<std::size_t>(edges.size(), 4); ++j) {
            if (const auto size = check(graph.Edge(edges[i]), graph.Edge(edges[j]))) {
                return size;
            }
        }
    }
    return std::nullopt;
}

std::vector<Candidate> FindCandidates(const FaceGraph& graph) {
    std::vector<Candidate> out;
    std::map<int, std::size_t> owner; // Of each face
    const auto add = [&](int face, bool chamfer, double size, double second) {
        const double low = std::min(size, second);
        const double high = std::max(size, second);
        std::size_t at = 0;
        while (at < out.size() && !(out[at].chamfer == chamfer && SameSize(out[at].size, low) &&
                                    SameSize(out[at].secondSize, high))) {
            ++at;
        }
        if (at == out.size()) {
            out.push_back({chamfer, low, high, {}});
        }
        out[at].faces.push_back(face);
        owner[face] = at;
    };
    for (int i = 0; i < graph.Count(); ++i) {
        if (const auto radius = FilletRadius(graph, i)) {
            add(i, false, *radius, *radius);
        } else if (const auto size = ChamferSize(graph, i)) {
            add(i, true, size->first, size->second);
        }
    }
    // The patches where several blends meet in a corner go with them.
    const auto blends = owner;
    for (int i = 0; i < graph.Count(); ++i) {
        const GraphFace& face = graph.Face(i);
        if (blends.contains(i) || face.edges.size() < 2) {
            continue;
        }
        std::map<std::size_t, int> around;
        bool smooth = true;
        for (const int e : face.edges) {
            smooth = smooth && graph.Edge(e).smooth;
            if (const auto found = blends.find(graph.Edge(e).Other(i)); found != blends.end()) {
                ++around[found->second];
            }
        }
        for (const auto& [at, count] : around) {
            const bool corner = out[at].chamfer
                                    ? face.type == GeomAbs_Plane && count >= 3 && face.edges.size() == 3
                                    : smooth && count >= 2 && face.type != GeomAbs_Plane;
            if (corner && face.area < 40.0 * out[at].secondSize * out[at].secondSize) {
                out[at].faces.push_back(i);
                break;
            }
        }
    }
    std::vector<bool> isBlend(static_cast<std::size_t>(graph.Count()));
    for (const auto& each : out) {
        for (const int f : each.faces) {
            isBlend[static_cast<std::size_t>(f)] = true;
        }
    }
    for (auto& each : out) {
        each.atFreeForm = std::any_of(each.faces.begin(), each.faces.end(), [&](int f) {
            return std::any_of(graph.Face(f).edges.begin(), graph.Face(f).edges.end(), [&](int e) {
                const int other = graph.Edge(e).Other(f);
                return !isBlend[static_cast<std::size_t>(other)] && graph.Face(other).type >= GeomAbs_BezierSurface;
            });
        });
    }
    // The smallest blends usually came last.
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.size < b.size; });
    return out;
}

/// The part with sharp edges, and those edges.
struct Sharp {
    TopoDS_Shape part;
    std::vector<int> edges;
};

std::optional<Sharp> Sharpened(const TopoDS_Shape& part, const std::vector<int>& faces, double size) {
    Sharp out;
    out.part = WithoutFaces(part, faces);
    if (out.part.IsNull()) {
        return std::nullopt;
    }
    const ShapeMap edges = SubShapes(out.part, TopAbs_EDGE);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edges.FindKey(i));
        const bool isNew = Try(false, [&] {
            // A new edge lies off the old surface everywhere. A longer one still starts on it.
            return DistanceToSurface(PointOn(edge, 0.5), part) > 0.02 * size &&
                   DistanceToSurface(PointOn(edge, 0.31), part) > 0.02 * size;
        });
        if (isNew) {
            out.edges.push_back(i - 1);
        }
    }
    return out.edges.empty() ? std::nullopt : std::optional(std::move(out));
}

std::vector<TopoDS_Edge> EdgesAt(const TopoDS_Shape& part, const std::vector<int>& indices) {
    const ShapeMap edges = SubShapes(part, TopAbs_EDGE);
    std::vector<TopoDS_Edge> out;
    for (const int i : indices) {
        out.push_back(TopoDS::Edge(edges.FindKey(i + 1)));
    }
    return out;
}

/// Puts the blend back on the sharp edges.
TopoDS_Shape Blended(const Sharp& sharp, const BlendStep& blend) {
    const auto body = kernel::FromOcctShape(sharp.part);
    const auto made =
        blend.chamfer
            ? KernelAdapter::ChamferEdges(body, kernel::ChamferSpec{sharp.edges, blend.size, blend.secondSize, 0.0, blend.flipped})
            : KernelAdapter::FilletEdges(body, kernel::FilletSpec{sharp.edges, blend.size, 0.0, false});
    return made ? kernel::OcctShape(made.value) : TopoDS_Shape();
}

/// How much the volume may change when these faces move by `slack`.
double ApartBy(double slack, const FaceGraph& graph, const std::vector<int>& faces) {
    double area = 0.0;
    for (const int f : faces) {
        area += graph.Face(f).area;
    }
    return slack * area;
}

std::optional<Peeled> TakeOff(const TopoDS_Shape& part, const FaceGraph& graph, const Candidate& candidate, const std::vector<int>& faces,
                              double slack) {
    const auto sharp = Sharpened(part, faces, candidate.size);
    if (!sharp) {
        return std::nullopt;
    }
    BlendStep blend{candidate.chamfer, candidate.size, 0.0, false, EdgesAt(sharp->part, sharp->edges)};
    if (candidate.chamfer && !SameSize(candidate.size, candidate.secondSize)) {
        blend.secondSize = candidate.secondSize;
    }
    const double volume = VolumeOf(part);
    std::optional<Peeled> best;
    double off = 0.0;
    for (const bool flipped : {false, true}) {
        blend.flipped = flipped;
        if (const auto made = Blended(*sharp, blend); AreSame(part, made, ApartBy(slack, graph, faces))) {
            // Both ways can have the volume of a measured part, so the borders decide.
            double now = 0.0;
            for (const int f : slack > 0.0 && blend.secondSize > 0.0 ? faces : std::vector<int>()) {
                for (const int e : graph.Face(f).edges) {
                    now = std::max(now, DistanceToSurface(graph.Edge(e).middle, made));
                }
            }
            if (!best || now < off) {
                best = Peeled{{blend, volume, part}, sharp->part};
                off = now;
            }
        }
        if (blend.secondSize == 0.0 || (best && slack <= 0.0)) {
            break;
        }
    }
    return best;
}

/// Takes all fillets off at once, for corners where different radii run into each other.
std::vector<Peeled> TakeAllOff(const TopoDS_Shape& part, const FaceGraph& graph, const std::vector<Candidate>& all,
                               double slack) {
    std::vector<int> faces;
    for (const auto& c : all) {
        faces.insert(faces.end(), c.faces.begin(), c.faces.end());
    }
    const auto sharp = Sharpened(part, faces, all.front().size);
    if (!sharp) {
        return {};
    }
    // Each sharp edge belongs to the blend that lies closest to it.
    std::vector<std::vector<TopoDS_Edge>> edgesOf(all.size());
    for (const auto& edge : EdgesAt(sharp->part, sharp->edges)) {
        std::size_t best = 0;
        double closest = -1.0;
        for (std::size_t i = 0; i < all.size(); ++i) {
            for (const int f : all[i].faces) {
                const double distance = DistanceToSurface(PointOn(edge, 0.5), graph.Face(f).face);
                if (closest < 0.0 || distance < closest) {
                    closest = distance;
                    best = i;
                }
            }
        }
        edgesOf[best].push_back(edge);
    }
    // The largest first, the way it is usually done.
    std::vector<Peeled> out;
    Sharp current = *sharp;
    for (std::size_t i = all.size(); i-- > 0;) {
        if (edgesOf[i].empty()) {
            continue;
        }
        current.edges.clear();
        const ShapeMap edges = SubShapes(current.part, TopAbs_EDGE);
        for (int e = 1; e <= edges.Extent(); ++e) {
            const gp_Pnt middle = PointOn(TopoDS::Edge(edges.FindKey(e)), 0.5);
            for (const auto& wanted : edgesOf[i]) {
                if (DistanceToSurface(middle, wanted) < 1.0e-5) {
                    current.edges.push_back(e - 1);
                    break;
                }
            }
        }
        if (current.edges.empty()) {
            return {};
        }
        BlendStep blend{all[i].chamfer, all[i].size, 0.0, false, EdgesAt(current.part, current.edges)};
        if (blend.chamfer && !SameSize(all[i].size, all[i].secondSize)) {
            return {}; // Which side is which can't be told here.
        }
        const TopoDS_Shape next = Blended(current, blend);
        if (next.IsNull()) {
            return {};
        }
        out.push_back({{blend, VolumeOf(next), next}, current.part});
        current.part = next;
    }
    if (out.empty() || !AreSame(part, current.part, ApartBy(slack, graph, faces))) {
        return {};
    }
    std::reverse(out.begin(), out.end());
    return out;
}

/// Whether these faces go over smoothly into a smaller blend. That one was made later, so it has to come off first.
bool RunIntoSmaller(const FaceGraph& graph, const std::vector<int>& faces, const std::vector<Candidate>& all, double size) {
    return std::any_of(faces.begin(), faces.end(), [&](int f) {
        return std::any_of(graph.Face(f).edges.begin(), graph.Face(f).edges.end(), [&](int e) {
            const int other = graph.Edge(e).Other(f);
            return graph.Edge(e).smooth && std::any_of(all.begin(), all.end(), [&](const Candidate& c) {
                       return c.size < size && !SameSize(c.size, size) &&
                              std::find(c.faces.begin(), c.faces.end(), other) != c.faces.end();
                   });
        });
    });
}

/// One of the blends beside freely formed faces. Closing the gap there takes seconds to minutes for each edge, and
/// Open CASCADE can't be stopped within one. So a single edge shows first whether it works at all.
std::optional<Peeled> TakeOffAtFreeForm(const TopoDS_Shape& part, const FaceGraph& graph, const std::vector<Candidate>& all,
                                        const Deadline& deadline, double slack) {
    for (const auto& candidate : all) {
        if (!candidate.atFreeForm) {
            continue;
        }
        const auto groups = ConnectedGroups(graph, candidate.faces);
        for (const auto& group : groups) {
            if (deadline.Passed()) {
                return std::nullopt;
            }
            if (RunIntoSmaller(graph, group, all, candidate.size)) {
                continue;
            }
            const auto take = [&](const std::vector<int>& faces) {
                return Try(std::optional<Peeled>(), [&] { return TakeOff(part, graph, candidate, faces, slack); });
            };
            if (auto one = take(group)) {
                auto together = groups.size() > 1 ? take(candidate.faces) : std::nullopt;
                return together ? std::move(together) : std::move(one);
            }
        }
    }
    return std::nullopt;
}

} // namespace

std::vector<Peeled> PeelBlendsAtFreeForms(const TopoDS_Shape& part, const Deadline& deadline, double slack) {
    std::vector<Peeled> out;
    while (!deadline.Passed()) {
        const TopoDS_Shape current = out.empty() ? part : out.back().rest;
        const FaceGraph graph(current);
        auto found = TakeOffAtFreeForm(current, graph, FindCandidates(graph), deadline, slack);
        if (!found) {
            break;
        }
        out.push_back(std::move(*found));
    }
    return out;
}

std::vector<Peeled> PeelBlends(const TopoDS_Shape& part, const Deadline& deadline, double slack) {
    std::vector<Peeled> out;
    TopoDS_Shape current = part;
    for (bool progress = true; progress && !deadline.Passed();) {
        progress = false;
        const FaceGraph graph(current);
        auto candidates = FindCandidates(graph);
        std::erase_if(candidates, [](const Candidate& c) { return c.atFreeForm; });
        std::optional<Peeled> found;
        for (std::size_t i = 0; i < candidates.size() && !found && !deadline.Passed(); ++i) {
            found = Try(std::optional<Peeled>(), [&] { return TakeOff(current, graph, candidates[i], candidates[i].faces, slack); });
        }
        if (!found && candidates.size() > 1 && !deadline.Passed()) {
            auto all = Try(std::vector<Peeled>(), [&] { return TakeAllOff(current, graph, candidates, slack); });
            if (!all.empty()) {
                current = all.back().rest;
                std::move(all.begin(), all.end(), std::back_inserter(out));
                progress = true;
                continue;
            }
        }
        // One of several blends of the same size may be the only one that does not work.
        for (std::size_t i = 0; i < candidates.size() && !found; ++i) {
            const auto groups = ConnectedGroups(graph, candidates[i].faces);
            for (std::size_t g = 0; g < groups.size() && groups.size() > 1 && !found && !deadline.Passed(); ++g) {
                found = Try(std::optional<Peeled>(), [&] { return TakeOff(current, graph, candidates[i], groups[g], slack); });
            }
        }
        if (found) {
            current = found->rest;
            out.push_back(std::move(*found));
            progress = true;
        }
    }
    return out;
}

} // namespace spark3d::recognition
