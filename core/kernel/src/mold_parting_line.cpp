#include "mold_dividing.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <cstddef>
#include <map>
#include <utility>
#include <vector>

// Which half each face belongs to, and the line between the halves.
namespace spark3d::kernel::mold {

namespace {

constexpr double kSlack = 5.0e-3;  // What a face may still look the wrong way after it was divided

const char* const kBrokenLine =
    "The parting line cannot be followed around the part: it forks or stops. "
    "Try another pull direction, or let the other half form the straight walls";

enum class Look { Up,
                  Down,
                  Wall };

/// True when something of the part lies in the way of a face that moves up or down.
bool Blocked(IntCurvesFace_ShapeIntersector& ray, const std::vector<Sample>& samples, bool upwards, double size) {
    int inside = 0;
    for (const Sample& sample : samples) {
        // A ray from a border can graze the neighboring face. A quarter of the others is enough here.
        if (!sample.inside || inside++ % 4 != 0) {
            continue;
        }
        // Starts just off the face, so that the face itself does not count.
        const gp_Pnt start = sample.point.Translated(sample.normal * (1.0e-4 * size));
        ray.Perform(gp_Lin(start, upwards ? gp::DZ() : gp_Dir(0.0, 0.0, -1.0)), 0.0, 4.0 * size);
        if (ray.IsDone() && ray.NbPnt() > 0) {
            return true;
        }
    }
    return false;
}

std::vector<gp_Pnt> PointsAlong(const TopoDS_Edge& edge, double size) {
    std::vector<gp_Pnt> points;
    const BRepAdaptor_Curve curve(TopoDS::Edge(edge.Oriented(TopAbs_FORWARD)));
    const GCPnts_TangentialDeflection spread(curve, 0.15, 2.0e-3 * size, 2);
    for (int i = 1; i <= spread.NbPoints(); ++i) {
        points.push_back(spread.Value(i));
    }
    if (edge.Orientation() == TopAbs_REVERSED) {
        std::reverse(points.begin(), points.end());
    }
    return points;
}

void Measure(Loop& loop, double size) {
    for (const TopoDS_Edge& edge : loop.edges) {
        const auto points = PointsAlong(edge, size);
        loop.points.insert(loop.points.end(), points.begin() + (loop.points.empty() ? 0 : 1), points.end());
    }
    if (loop.points.empty()) {
        Fail(kBrokenLine);
    }
    loop.points.back() = loop.points.front();
    loop.xLow = loop.xHigh = loop.points.front().X();
    loop.yLow = loop.yHigh = loop.points.front().Y();
    loop.zLow = loop.zHigh = loop.points.front().Z();
    for (const gp_Pnt& p : loop.points) {
        loop.xLow = std::min(loop.xLow, p.X());
        loop.xHigh = std::max(loop.xHigh, p.X());
        loop.yLow = std::min(loop.yLow, p.Y());
        loop.yHigh = std::max(loop.yHigh, p.Y());
        loop.zLow = std::min(loop.zLow, p.Z());
        loop.zHigh = std::max(loop.zHigh, p.Z());
    }
}

} // namespace

PartFaces AssignHalves(const TopoDS_Solid& solid, bool wallsToCore, double size, const std::vector<WallCut>& cuts) {
    PartFaces part;
    part.faces = SubShapes(solid, TopAbs_FACE);
    const int count = part.faces.Extent();
    std::vector<Look> look(static_cast<std::size_t>(count), Look::Wall);
    for (int i = 0; i < count; ++i) {
        part.samples.push_back(SampleFace(TopoDS::Face(part.faces.FindKey(i + 1))));
        const Tilt tilt(part.samples.back());
        if (tilt.Up(kSlack) && tilt.Down(kSlack)) {
            Fail(kNoOutline);
        }
        if (tilt.Up() || tilt.Down()) {
            look[static_cast<std::size_t>(i)] = tilt.high > -tilt.low ? Look::Up : Look::Down;
        }
    }

    Ancestors owners;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, owners);
    std::vector<std::vector<int>> neighbors(static_cast<std::size_t>(count));
    for (int e = 1; e <= owners.Extent(); ++e) {
        // The two pieces of a wall that was cut do not hang together: that is what the cut is for.
        if (IsCutEdge(TopoDS::Edge(owners.FindKey(e)), cuts, 1.0e-6 * size + 1.0e-7)) {
            continue;
        }
        std::vector<int> around;
        for (const TopoDS_Shape& face : owners.FindFromIndex(e)) {
            around.push_back(part.faces.FindIndex(face) - 1);
        }
        for (const int a : around) {
            for (const int b : around) {
                if (a != b) {
                    neighbors[static_cast<std::size_t>(a)].push_back(b);
                }
            }
        }
    }

    IntCurvesFace_ShapeIntersector ray;
    ray.Load(solid, 1.0e-7);
    part.half.assign(static_cast<std::size_t>(count), Half::Cavity);
    std::vector<char> seen(static_cast<std::size_t>(count), 0);
    for (int i = 0; i < count; ++i) {
        const auto at = static_cast<std::size_t>(i);
        if (look[at] != Look::Wall) {
            part.half[at] = look[at] == Look::Up ? Half::Cavity : Half::Core;
            continue;
        }
        if (seen[at] != 0) {
            continue;
        }
        // Walls that hang together come out of the same half, whichever faces they end at.
        std::vector<int> group{i};
        seen[at] = 1;
        bool up = false;
        bool down = false;
        for (std::size_t next = 0; next < group.size(); ++next) {
            for (const int other : neighbors[static_cast<std::size_t>(group[next])]) {
                const auto o = static_cast<std::size_t>(other);
                up = up || look[o] == Look::Up;
                down = down || look[o] == Look::Down;
                if (look[o] == Look::Wall && seen[o] == 0) {
                    seen[o] = 1;
                    group.push_back(other);
                }
            }
        }
        const bool free = up == down; // The group can go either way
        const Half half = free ? (wallsToCore ? Half::Core : Half::Cavity) : (up ? Half::Cavity : Half::Core);
        for (const int member : group) {
            const auto m = static_cast<std::size_t>(member);
            part.half[m] = half;
            // Except a wall that is caught in that half and free in the other, like the riser of a
            // step in the underside: it makes a step in the parting line instead of an undercut.
            if (free && Blocked(ray, part.samples[m], half == Half::Cavity, size) &&
                !Blocked(ray, part.samples[m], half != Half::Cavity, size)) {
                part.half[m] = half == Half::Cavity ? Half::Core : Half::Cavity;
            }
        }
    }
    for (std::size_t i = 0; i < part.half.size(); ++i) {
        if (Blocked(ray, part.samples[i], part.half[i] == Half::Cavity, size)) {
            Fail(kUndercut);
        }
    }
    return part;
}

std::vector<Loop> PartingLoops(const TopoDS_Solid& solid, const PartFaces& part, double size) {
    Ancestors owners;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, owners);
    std::vector<TopoDS_Edge> edges;
    for (int e = 1; e <= owners.Extent(); ++e) {
        const TopoDS_Edge edge = TopoDS::Edge(owners.FindKey(e).Oriented(TopAbs_FORWARD));
        bool cavity = false;
        bool core = false;
        for (const TopoDS_Shape& face : owners.FindFromIndex(e)) {
            const Half half = part.half[static_cast<std::size_t>(part.faces.FindIndex(face) - 1)];
            cavity = cavity || half == Half::Cavity;
            core = core || half == Half::Core;
        }
        if (cavity && core && !BRep_Tool::Degenerated(edge)) {
            edges.push_back(edge);
        }
    }

    ShapeMap corners;
    std::vector<std::pair<int, int>> ends; // The corners of every edge, from 1
    std::map<int, std::vector<std::size_t>> meeting;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        TopoDS_Vertex first;
        TopoDS_Vertex last;
        TopExp::Vertices(edges[i], first, last);
        if (first.IsNull() || last.IsNull()) {
            Fail(kBrokenLine);
        }
        ends.emplace_back(corners.Add(first), corners.Add(last));
        meeting[ends.back().first].push_back(i);
        meeting[ends.back().second].push_back(i);
    }
    for (const auto& [corner, edgesThere] : meeting) {
        if (edgesThere.size() != 2) {
            Fail(kBrokenLine);
        }
    }

    std::vector<Loop> loops;
    std::vector<char> used(edges.size(), 0);
    for (std::size_t start = 0; start < edges.size(); ++start) {
        if (used[start] != 0) {
            continue;
        }
        Loop loop;
        std::size_t current = start;
        int corner = ends[start].first;
        while (used[current] == 0) {
            used[current] = 1;
            const bool forward = ends[current].first == corner;
            loop.edges.push_back(forward ? edges[current] : TopoDS::Edge(edges[current].Reversed()));
            corner = forward ? ends[current].second : ends[current].first;
            const auto& there = meeting[corner];
            current = there[0] == current ? there[1] : there[0];
        }
        if (corner != ends[start].first) {
            Fail(kBrokenLine);
        }
        Measure(loop, size);
        loops.push_back(std::move(loop));
    }
    if (loops.empty()) {
        Fail("No parting line was found around the part. Try another pull direction");
    }
    const auto outer = std::max_element(loops.begin(), loops.end(), [](const Loop& a, const Loop& b) {
        return a.Footprint() < b.Footprint();
    });
    std::iter_swap(loops.begin(), outer);
    return loops;
}

TopoDS_Wire WireOf(const Loop& loop) {
    BRepBuilderAPI_MakeWire wire;
    for (const TopoDS_Edge& edge : loop.edges) {
        wire.Add(edge);
    }
    if (!wire.IsDone()) {
        Fail(kBrokenLine);
    }
    return wire.Wire();
}

} // namespace spark3d::kernel::mold
