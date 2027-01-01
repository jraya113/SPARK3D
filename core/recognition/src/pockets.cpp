#include "face_graph.hpp"
#include "steps.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepTools.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pln.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <set>

namespace spark3d::recognition {

namespace {

/// What rises from or sinks into a flat face within one of its inner loops.
struct Island {
    TopoDS_Wire loop;
    gp_Pnt at;
    gp_Dir direction; // From the flat face to the other end
    double length = 0.0;
    bool sinks = false;
    bool through = false;
};

bool RunsAlong(const GraphFace& face, const gp_Dir& direction) {
    switch (face.type) {
    case GeomAbs_Plane: return ArePerpendicular(face.normal, direction);
    case GeomAbs_Cylinder: return AreParallel(face.axis, direction);
    default: return false;
    }
}

std::optional<Island> IslandIn(const FaceGraph& graph, int base, const TopoDS_Wire& loop) {
    const GraphFace& flat = graph.Face(base);
    const ShapeMap own = SubShapes(loop, TopAbs_EDGE);
    std::vector<int> walls;
    bool convex = false;
    for (const int e : flat.edges) {
        const GraphEdge& edge = graph.Edge(e);
        if (!own.Contains(edge.edge)) {
            continue;
        }
        const int wall = edge.Other(base);
        if (!RunsAlong(graph.Face(wall), flat.normal) || (!walls.empty() && edge.convex != convex)) {
            return std::nullopt;
        }
        convex = edge.convex;
        walls.push_back(wall);
    }
    if (walls.empty()) {
        return std::nullopt;
    }
    std::sort(walls.begin(), walls.end());
    walls.erase(std::unique(walls.begin(), walls.end()), walls.end());

    Island out;
    out.loop = loop;
    out.at = flat.middle;
    out.sinks = convex;
    out.direction = convex ? flat.normal.Reversed() : flat.normal;
    const double level = Along(out.direction, flat.middle);
    // All walls must end in flat faces at the same height.
    std::set<int> ends;
    for (const int wall : walls) {
        for (const int e : graph.Face(wall).edges) {
            const int next = graph.Edge(e).Other(wall);
            if (next == base ? !own.Contains(graph.Edge(e).edge) : false) {
                return std::nullopt;
            }
            if (next == base || std::binary_search(walls.begin(), walls.end(), next)) {
                continue;
            }
            const GraphFace& end = graph.Face(next);
            if (end.type != GeomAbs_Plane || !AreParallel(end.normal, flat.normal)) {
                return std::nullopt;
            }
            const double length = Along(out.direction, end.middle) - level;
            if (length < 1.0e-5 || (out.length > 0.0 && std::abs(length - out.length) > 1.0e-5)) {
                return std::nullopt;
            }
            out.length = length;
            ends.insert(next);
        }
    }
    if (ends.size() != 1) {
        return std::nullopt;
    }
    // The floor of a pocket and the top of a boss look the same way as the flat face.
    const GraphFace& end = graph.Face(*ends.begin());
    out.through = end.normal.Dot(flat.normal) < 0.0;
    if (out.through && !out.sinks) {
        return std::nullopt; // A post between two walls belongs to both.
    }
    if (!out.through) {
        const bool enclosed = std::all_of(end.edges.begin(), end.edges.end(), [&](int e) {
            return std::binary_search(walls.begin(), walls.end(), graph.Edge(e).Other(*ends.begin()));
        });
        if (!enclosed) {
            return std::nullopt;
        }
    }
    return out;
}

std::optional<Peeled> TakeOff(const TopoDS_Shape& part, const Island& island) {
    const gp_Pln plane(island.at, island.direction);
    BRepBuilderAPI_MakeFace maker(plane, island.loop, true);
    if (!maker.IsDone()) {
        return std::nullopt;
    }
    TopoDS_Face profile = maker.Face();
    if (AreaOf(profile) < 0.0) {
        profile.Reverse();
    }
    const TopoDS_Shape prism = Extruded(profile, island.direction, island.length);
    if (prism.IsNull()) {
        return std::nullopt;
    }
    const TopoDS_Shape rest = Tidy(island.sinks ? Fuse(part, prism) : Cut(part, prism));
    if (rest.IsNull()) {
        return std::nullopt;
    }
    const double volume = VolumeOf(part);
    const double change = std::abs(VolumeOf(prism));
    const double expected = island.sinks ? volume + change : volume - change;
    if (std::abs(VolumeOf(rest) - expected) > 1.0e-6 * volume) {
        return std::nullopt; // Something else lies inside.
    }
    PrismStep step;
    step.profile = profile;
    step.direction = island.direction;
    step.length = island.length;
    step.op = island.sinks ? kernel::BooleanOp::Cut : kernel::BooleanOp::Fuse;
    step.through = island.through;
    return Peeled{{step, volume, part}, rest};
}

} // namespace

std::vector<Peeled> PeelPockets(const TopoDS_Shape& part, const Deadline& deadline, double slack) {
    std::vector<Peeled> out;
    TopoDS_Shape current = part;
    for (bool progress = true; progress && !deadline.Passed();) {
        progress = false;
        // What stood inside may be gone by now.
        if (auto hollow = PeelShells(current, deadline, slack); !hollow.empty()) {
            current = hollow.back().rest;
            std::move(hollow.begin(), hollow.end(), std::back_inserter(out));
        }
        const FaceGraph graph(current);
        for (int f = 0; f < graph.Count() && !progress; ++f) {
            const GraphFace& face = graph.Face(f);
            if (face.type != GeomAbs_Plane) {
                continue;
            }
            const TopoDS_Wire outer = BRepTools::OuterWire(face.face);
            for (TopExp_Explorer it(face.face, TopAbs_WIRE); it.More() && !progress && !deadline.Passed(); it.Next()) {
                const TopoDS_Wire loop = TopoDS::Wire(it.Current());
                if (loop.IsSame(outer)) {
                    continue;
                }
                auto found = Try(std::optional<Peeled>(), [&]() -> std::optional<Peeled> {
                    const auto island = IslandIn(graph, f, loop);
                    return island ? TakeOff(current, *island) : std::nullopt;
                });
                if (found) {
                    current = found->rest;
                    out.push_back(std::move(*found));
                    progress = true;
                }
            }
        }
    }
    return out;
}

} // namespace spark3d::recognition
