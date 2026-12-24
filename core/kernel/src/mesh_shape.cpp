#include "spark3d/kernel/mesh_shape.hpp"

#include "mesh_round.hpp"
#include "occt_helpers.hpp"

#include <BRepCheck_Analyzer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom_Line.hxx>
#include <Geom_Plane.hxx>
#include <Poly_Triangulation.hxx>
#include <Precision.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <numeric>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace spark3d::kernel {

namespace {

struct Cell {
    std::int64_t x = 0;
    std::int64_t y = 0;
    std::int64_t z = 0;
    bool operator==(const Cell&) const = default;
};

struct CellHash {
    std::size_t operator()(const Cell& c) const noexcept {
        const auto mix = [](std::uint64_t v) {
            v ^= v >> 31U;
            v *= 0x9E3779B97F4A7C15ULL;
            return v ^ (v >> 29U);
        };
        return static_cast<std::size_t>(mix(
            static_cast<std::uint64_t>(c.x) + mix(static_cast<std::uint64_t>(c.y) + mix(static_cast<std::uint64_t>(c.z)))));
    }
};

/// Gives corners at the same place the same index. Most files repeat a corner for every triangle.
std::vector<Index> JoinPoints(const std::vector<Vec3>& in, double tolerance, std::vector<gp_Pnt>& out) {
    const double size = 8.0 * tolerance;
    const auto cellOf = [size](double x, double y, double z) {
        return Cell{static_cast<std::int64_t>(std::floor(x / size)), static_cast<std::int64_t>(std::floor(y / size)),
                    static_cast<std::int64_t>(std::floor(z / size))};
    };
    std::unordered_map<Cell, std::vector<Index>, CellHash> cells;
    cells.reserve(in.size() / 3);
    std::vector<Index> joined;
    joined.reserve(in.size());
    for (const Vec3& p : in) {
        const gp_Pnt point = ToPoint(p);
        const Cell low = cellOf(p.x - tolerance, p.y - tolerance, p.z - tolerance);
        const Cell high = cellOf(p.x + tolerance, p.y + tolerance, p.z + tolerance);
        Index found = kNone;
        for (auto x = low.x; x <= high.x && found == kNone; ++x) {
            for (auto y = low.y; y <= high.y && found == kNone; ++y) {
                for (auto z = low.z; z <= high.z && found == kNone; ++z) {
                    if (const auto cell = cells.find({x, y, z}); cell != cells.end()) {
                        const auto same = std::find_if(cell->second.begin(), cell->second.end(), [&](Index i) {
                            return out[i].Distance(point) <= tolerance;
                        });
                        found = same == cell->second.end() ? kNone : *same;
                    }
                }
            }
        }
        if (found == kNone) {
            found = static_cast<Index>(out.size());
            out.push_back(point);
            cells[cellOf(p.x, p.y, p.z)].push_back(found);
        }
        joined.push_back(found);
    }
    return joined;
}

/// How far apart two corners may be that were meant to be the same. Mesh files hold about seven digits.
double RoundingOf(const std::vector<Vec3>& points) {
    double reach = 0.0;
    for (const auto& p : points) {
        reach = std::max({reach, std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    }
    return std::max(1.0e-6 * reach, 2.0 * Precision::Confusion());
}

std::vector<std::array<Index, 3>> JoinTriangles(const Triangles& in, double tolerance, std::vector<gp_Pnt>& points) {
    const auto joined = JoinPoints(in.points, tolerance, points);
    std::vector<std::array<Index, 3>> corners;
    corners.reserve(in.corners.size());
    for (const auto& [a, b, c] : in.corners) {
        const std::array<Index, 3> t{joined[a], joined[b], joined[c]};
        if (t[0] != t[1] && t[1] != t[2] && t[2] != t[0]) {
            corners.push_back(t);
        }
    }
    return corners;
}

/// Files sometimes list a triangle twice. Keeps one of them, and none when they face opposite ways,
/// because together they are a sheet without thickness.
void DropRepeatedTriangles(std::vector<std::array<Index, 3>>& corners) {
    struct Entry {
        std::array<Index, 3> sorted;
        bool turned = false;
        Index triangle = 0;
    };
    std::vector<Entry> entries;
    entries.reserve(corners.size());
    for (Index t = 0; t < corners.size(); ++t) {
        auto sorted = corners[t];
        std::rotate(sorted.begin(), std::min_element(sorted.begin(), sorted.end()), sorted.end());
        const bool turned = sorted[1] > sorted[2];
        if (turned) {
            std::swap(sorted[1], sorted[2]);
        }
        entries.push_back({sorted, turned, t});
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return std::tie(a.sorted, a.turned, a.triangle) < std::tie(b.sorted, b.turned, b.triangle);
    });
    std::vector<char> drop(corners.size(), 0);
    for (std::size_t i = 0; i < entries.size();) {
        std::size_t end = i + 1;
        while (end < entries.size() && entries[end].sorted == entries[i].sorted) {
            ++end;
        }
        const bool bothWays = entries[i].turned != entries[end - 1].turned;
        for (std::size_t k = bothWays ? i : i + 1; k < end; ++k) {
            drop[entries[k].triangle] = 1;
        }
        i = end;
    }
    std::size_t kept = 0;
    for (std::size_t t = 0; t < corners.size(); ++t) {
        if (drop[t] == 0) {
            corners[kept++] = corners[t];
        }
    }
    corners.resize(kept);
}

struct SideCounts {
    std::size_t open = 0;    // Edges with a triangle on one side only
    std::size_t crowded = 0; // Edges where more than two triangles meet
};

/// Finds the neighbour across every side. Sides without exactly one neighbour get none.
SideCounts FindTwins(ClosedMesh& mesh) {
    struct Side {
        Index low;
        Index high;
        Index half;
    };
    std::vector<Side> sides;
    sides.reserve(mesh.corners.size() * 3);
    for (Index half = 0; half < mesh.corners.size() * 3; ++half) {
        const Index from = mesh.From(half);
        const Index to = mesh.To(half);
        sides.push_back({std::min(from, to), std::max(from, to), half});
    }
    std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) {
        return std::tie(a.low, a.high, a.half) < std::tie(b.low, b.high, b.half);
    });
    mesh.twins.assign(sides.size(), kNone);
    SideCounts counts;
    for (std::size_t i = 0; i < sides.size();) {
        std::size_t end = i + 1;
        while (end < sides.size() && sides[end].low == sides[i].low && sides[end].high == sides[i].high) {
            ++end;
        }
        if (end - i == 2) {
            mesh.twins[sides[i].half] = sides[i + 1].half;
            mesh.twins[sides[i + 1].half] = sides[i].half;
        } else {
            ++(end - i == 1 ? counts.open : counts.crowded);
        }
        i = end;
    }
    return counts;
}

/// Splits the mesh into connected parts, and turns triangles around that face the other way than
/// their neighbours. False when that is impossible.
bool Orient(ClosedMesh& mesh) {
    const auto count = static_cast<Index>(mesh.corners.size());
    std::vector<char> flip(count, 0);
    mesh.partCount = 0;
    mesh.parts.assign(count, -1);
    std::vector<Index> open;
    for (Index seed = 0; seed < count; ++seed) {
        if (mesh.parts[seed] >= 0) {
            continue;
        }
        mesh.parts[seed] = mesh.partCount;
        open.assign(1, seed);
        while (!open.empty()) {
            const Index t = open.back();
            open.pop_back();
            for (Index half = 3 * t; half < 3 * t + 3; ++half) {
                if (mesh.twins[half] == kNone) {
                    continue;
                }
                const Index other = mesh.twins[half] / 3;
                // Neighbours that agree run along their common side in opposite directions.
                const bool differs = mesh.From(half) == mesh.From(mesh.twins[half]);
                const char wanted = static_cast<char>(differs ? !flip[t] : flip[t]);
                if (mesh.parts[other] < 0) {
                    mesh.parts[other] = mesh.partCount;
                    flip[other] = wanted;
                    open.push_back(other);
                } else if (flip[other] != wanted) {
                    return false;
                }
            }
        }
        ++mesh.partCount;
    }
    if (std::none_of(flip.begin(), flip.end(), [](char f) { return f != 0; })) {
        return true;
    }
    for (Index t = 0; t < count; ++t) {
        if (flip[t] != 0) {
            std::swap(mesh.corners[t][1], mesh.corners[t][2]);
        }
    }
    static_cast<void>(FindTwins(mesh)); // The neighbours are the same, but the sides changed places.
    return true;
}

double SizeOf(const std::vector<gp_Pnt>& points, const std::vector<Index>& used) {
    gp_Pnt low = points[used.front()];
    gp_Pnt high = low;
    for (const Index i : used) {
        const gp_Pnt& p = points[i];
        low.SetCoord(std::min(low.X(), p.X()), std::min(low.Y(), p.Y()), std::min(low.Z(), p.Z()));
        high.SetCoord(std::max(high.X(), p.X()), std::max(high.Y(), p.Y()), std::max(high.Z(), p.Z()));
    }
    return low.Distance(high);
}

/// The same for both directions of a side.
std::uint64_t SideKey(Index a, Index b) {
    return (std::uint64_t{std::min(a, b)} << 32U) | std::max(a, b);
}

/// Covers a loop with triangles that have the smallest area together. Uses no side that the mesh
/// already has, because three triangles would meet there. Empty when that is impossible.
std::vector<std::array<Index, 3>> CoverLoop(const std::vector<gp_Pnt>& points, const std::vector<Index>& loop,
                                            const std::unordered_set<std::uint64_t>& taken) {
    const std::size_t n = loop.size();
    if (n < 3) {
        return {};
    }
    const auto at = [&](std::size_t i) -> const gp_Pnt& { return points[loop[i]]; };
    // best[i][k] is the cost of covering the corners from i to k, and via[i][k] the third corner of
    // the triangle at the side from i to k.
    constexpr double kImpossible = std::numeric_limits<double>::infinity();
    std::vector<double> best(n * n, 0.0);
    std::vector<std::size_t> via(n * n, 0);
    for (std::size_t span = 2; span < n; ++span) {
        for (std::size_t i = 0; i + span < n; ++i) {
            const std::size_t k = i + span;
            best[i * n + k] = kImpossible;
            const bool isNew = span + 1 < n;
            if (isNew && taken.contains(SideKey(loop[i], loop[k]))) {
                continue;
            }
            const gp_Vec side(at(i), at(k));
            // The length only decides between covers with the same area, such as on a flat gap.
            const double length = isNew ? 1.0e-6 * side.SquareMagnitude() : 0.0;
            for (std::size_t j = i + 1; j < k; ++j) {
                const double rest = best[i * n + j] + best[j * n + k];
                if (rest >= best[i * n + k]) {
                    continue;
                }
                const double cost = rest + length + 0.5 * side.Crossed(gp_Vec(at(i), at(j))).Magnitude();
                if (cost < best[i * n + k]) {
                    best[i * n + k] = cost;
                    via[i * n + k] = j;
                }
            }
        }
    }
    std::vector<std::array<Index, 3>> cover;
    if (best[n - 1] == kImpossible) {
        return cover;
    }
    std::vector<std::pair<std::size_t, std::size_t>> open{{0, n - 1}};
    while (!open.empty()) {
        const auto [i, k] = open.back();
        open.pop_back();
        if (k < i + 2) {
            continue;
        }
        const std::size_t j = via[i * n + k];
        cover.push_back({loop[i], loop[j], loop[k]});
        open.emplace_back(i, j);
        open.emplace_back(j, k);
    }
    return cover;
}

/// Covers every gap with triangles. The mesh must be oriented. Returns the reason when a gap is too
/// large, because then the mesh is more likely a surface that was never meant to be closed.
std::string CloseGaps(ClosedMesh& mesh, ClosedGaps& closed) {
    constexpr double kLargest = 0.25;          // Of the size of the mesh
    constexpr double kMostArea = 0.9;          // Of the surface of the part. A flat sheet needs all of it.
    constexpr std::size_t kMostCorners = 1000; // Covering takes time with the third power of this
    std::vector<double> areas(static_cast<std::size_t>(mesh.partCount), 0.0);
    for (Index t = 0; t < mesh.corners.size(); ++t) {
        areas[static_cast<std::size_t>(mesh.parts[t])] += mesh.AreaVector(t).Magnitude();
    }
    std::vector<Index> all(mesh.points.size());
    std::iota(all.begin(), all.end(), Index{0});
    const double limit = kLargest * SizeOf(mesh.points, all);
    std::unordered_set<std::uint64_t> taken;
    taken.reserve(mesh.twins.size());
    for (Index half = 0; half < mesh.twins.size(); ++half) {
        taken.insert(SideKey(mesh.From(half), mesh.To(half)));
    }
    std::vector<char> seen(mesh.twins.size(), 0);
    std::vector<std::array<Index, 3>> added;
    std::string reason;
    const auto cover = [&](const std::vector<Index>& loop, int part) {
        const double size = SizeOf(mesh.points, loop);
        const char* const tooLarge = "The mesh has a gap that is too large to close, so it does not enclose a volume";
        if (size > limit || loop.size() > kMostCorners) {
            reason = tooLarge;
            return false;
        }
        const auto triangles = CoverLoop(mesh.points, loop, taken);
        if (triangles.empty()) {
            reason = "The mesh has a gap that cannot be closed, so it does not enclose a volume";
            return false;
        }
        double area = 0.0;
        for (const auto& [a, b, c] : triangles) {
            taken.insert({SideKey(a, b), SideKey(b, c), SideKey(c, a)});
            area += 0.5 * gp_Vec(mesh.points[a], mesh.points[b]).Crossed(gp_Vec(mesh.points[a], mesh.points[c])).Magnitude();
        }
        if (area > kMostArea * areas[static_cast<std::size_t>(part)]) {
            reason = tooLarge; // The part is a sheet, and its own outline is the gap.
            return false;
        }
        added.insert(added.end(), triangles.begin(), triangles.end());
        ++closed.count;
        closed.largest = std::max(closed.largest, size);
        return true;
    };
    const auto count = static_cast<Index>(mesh.twins.size());
    for (Index first = 0; first < count; ++first) {
        if (mesh.twins[first] != kNone || seen[first] != 0) {
            continue;
        }
        // The gap lies on the other side, so its outline runs backwards. At each corner, turn
        // through the triangles around it until the next open side. Where the outline comes back
        // to a corner, two gaps touch there.
        const int part = mesh.parts[first / 3];
        std::vector<Index> loop;
        Index half = first;
        do {
            seen[half] = 1;
            const Index p = mesh.To(half);
            if (const auto before = std::find(loop.begin(), loop.end(), p); before != loop.end()) {
                if (!cover({before, loop.end()}, part)) {
                    return reason;
                }
                loop.erase(before, loop.end());
            }
            loop.push_back(p);
            half = ClosedMesh::Next(ClosedMesh::Next(half));
            while (mesh.twins[half] != kNone) {
                half = ClosedMesh::Next(ClosedMesh::Next(mesh.twins[half]));
            }
        } while (half != first && loop.size() <= kMostCorners);
        if (!cover(loop, part)) {
            return reason;
        }
    }
    mesh.corners.insert(mesh.corners.end(), added.begin(), added.end());
    return {};
}

/// Six times the volume inside each part. Negative when its triangles face inwards.
std::vector<double> PartVolumes(const ClosedMesh& mesh) {
    std::vector<double> volumes(static_cast<std::size_t>(mesh.partCount), 0.0);
    const gp_Pnt origin = mesh.points.front();
    for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
        const auto& [a, b, c] = mesh.corners[t];
        volumes[static_cast<std::size_t>(mesh.parts[t])] +=
            gp_Vec(origin, mesh.points[a]).DotCross(gp_Vec(origin, mesh.points[b]), gp_Vec(origin, mesh.points[c]));
    }
    return volumes;
}

/// How often a ray from `from` passes through each part. An odd number means that it starts inside.
std::vector<int> CountCrossings(const ClosedMesh& mesh, const gp_Pnt& from) {
    // An odd direction, so that the ray hardly ever meets an edge.
    const gp_Vec ray(0.5377, 0.2718, 0.7981);
    std::vector<int> crossings(static_cast<std::size_t>(mesh.partCount), 0);
    for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
        const auto& [a, b, c] = mesh.corners[t];
        const gp_Vec u(mesh.points[a], mesh.points[b]);
        const gp_Vec v(mesh.points[a], mesh.points[c]);
        const gp_Vec p = ray.Crossed(v);
        const double det = u.Dot(p);
        if (det == 0.0) {
            continue;
        }
        const gp_Vec s(mesh.points[a], from);
        const double x = s.Dot(p) / det;
        const gp_Vec q = s.Crossed(u);
        const double y = ray.Dot(q) / det;
        if (x >= 0.0 && y >= 0.0 && x + y <= 1.0 && v.Dot(q) / det > 0.0) {
            ++crossings[static_cast<std::size_t>(mesh.parts[t])];
        }
    }
    return crossings;
}

/// For every part, the part that it is a hollow space of, or -1 when it is a solid of its own.
/// Turns the parts around that face the wrong way for that.
std::vector<int> FindCavities(ClosedMesh& mesh) {
    const auto volumes = PartVolumes(mesh);
    std::vector<int> owners(volumes.size(), -1);
    std::vector<char> turn(volumes.size(), 0);
    std::vector<Index> anyTriangle(volumes.size(), 0);
    for (Index t = 0; t < mesh.corners.size(); ++t) {
        anyTriangle[static_cast<std::size_t>(mesh.parts[t])] = t;
    }
    for (std::size_t part = 0; part < volumes.size(); ++part) {
        if (volumes[part] >= 0.0) {
            continue;
        }
        // Facing inwards is right for a hollow space. Otherwise the whole part is inside out.
        const auto crossings = CountCrossings(mesh, mesh.points[mesh.corners[anyTriangle[part]][0]]);
        for (std::size_t other = 0; other < volumes.size(); ++other) {
            const bool closer = owners[part] < 0 || volumes[other] < volumes[static_cast<std::size_t>(owners[part])];
            if (other != part && volumes[other] > 0.0 && crossings[other] % 2 == 1 && closer) {
                owners[part] = static_cast<int>(other);
            }
        }
        turn[part] = owners[part] < 0 ? 1 : 0;
    }
    if (std::any_of(turn.begin(), turn.end(), [](char t) { return t != 0; })) {
        for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
            if (turn[static_cast<std::size_t>(mesh.parts[t])] != 0) {
                std::swap(mesh.corners[t][1], mesh.corners[t][2]);
            }
        }
        static_cast<void>(FindTwins(mesh)); // It was closed before, so it still is.
    }
    return owners;
}

/// Groups neighbouring triangles that lie in one plane. `regionOf` gets the group of each triangle.
std::vector<FlatRegion> FindFlatRegions(const ClosedMesh& mesh, std::vector<Index>& regionOf) {
    const auto count = static_cast<Index>(mesh.corners.size());
    const double flat = 2.0 * mesh.tolerance;
    std::vector<double> areas(count);
    std::vector<Index> longest(count); // The longest half-edge of each triangle
    std::vector<char> sliver(count);
    for (Index t = 0; t < count; ++t) {
        areas[t] = mesh.AreaVector(t).Magnitude();
        const auto length = [&mesh](Index half) { return mesh.points[mesh.From(half)].Distance(mesh.points[mesh.To(half)]); };
        longest[t] = std::max({3 * t, 3 * t + 1, 3 * t + 2}, [&](Index a, Index b) { return length(a) < length(b); });
        sliver[t] = 2.0 * areas[t] <= flat * length(longest[t]) ? 1 : 0;
    }
    // Large triangles know their plane best, and slivers do not know it at all.
    std::vector<Index> order(count);
    std::iota(order.begin(), order.end(), Index{0});
    std::stable_sort(order.begin(), order.end(), [&areas](Index a, Index b) { return areas[a] > areas[b]; });

    constexpr double kSameDirection = 0.999998; // Cosine of 0.11 degrees
    std::vector<Index> planeOf(count, kNone); // The triangle that gives the plane
    std::vector<Index> passed(count, kNone);  // Slivers that the search went through, and for which plane
    std::vector<Index> open;
    for (const Index seed : order) {
        if (planeOf[seed] != kNone || sliver[seed] != 0) {
            continue;
        }
        const gp_Pnt origin = mesh.points[mesh.corners[seed][0]];
        const gp_Vec normal = mesh.AreaVector(seed) / areas[seed];
        const auto fits = [&](Index t) {
            return std::all_of(mesh.corners[t].begin(), mesh.corners[t].end(), [&](Index p) {
                return std::abs(gp_Vec(origin, mesh.points[p]).Dot(normal)) <= flat;
            }) && (sliver[t] != 0 || mesh.AreaVector(t).Dot(normal) >= kSameDirection * areas[t]);
        };
        planeOf[seed] = seed;
        open.assign(1, seed);
        while (!open.empty()) {
            const Index t = open.back();
            open.pop_back();
            for (Index half = 3 * t; half < 3 * t + 3; ++half) {
                const Index other = mesh.twins[half] / 3;
                if (planeOf[other] != kNone || passed[other] == seed || !fits(other)) {
                    continue;
                }
                (sliver[other] != 0 ? passed : planeOf)[other] = seed;
                open.push_back(other);
            }
        }
    }

    // A sliver goes to the triangle at its longest side. Its third corner lies on that side, so
    // the outline stays straight there. On any other side the outline would fold back on itself.
    std::vector<Index> waiting;
    std::copy_if(order.begin(), order.end(), std::back_inserter(waiting), [&](Index t) { return sliver[t] != 0; });
    for (bool anySide = false; !waiting.empty();) {
        std::vector<Index> rest;
        for (const Index t : waiting) {
            Index plane = planeOf[mesh.twins[longest[t]] / 3];
            for (Index half = 3 * t; anySide && plane == kNone && half < 3 * t + 3; ++half) {
                plane = planeOf[mesh.twins[half] / 3];
            }
            planeOf[t] = plane;
            if (plane == kNone) {
                rest.push_back(t);
            }
        }
        if (rest.size() == waiting.size()) {
            if (anySide) {
                planeOf[rest.front()] = rest.front(); // Nothing but slivers here
            }
            anySide = true;
        } else {
            anySide = false;
        }
        waiting = std::move(rest);
        std::erase_if(waiting, [&](Index t) { return planeOf[t] != kNone; });
    }

    // Each connected piece of a plane is a face of its own.
    std::vector<FlatRegion> regions;
    regionOf.assign(count, kNone);
    for (Index first = 0; first < count; ++first) {
        if (regionOf[first] != kNone) {
            continue;
        }
        const auto id = static_cast<Index>(regions.size());
        gp_Vec sum = mesh.AreaVector(first);
        regionOf[first] = id;
        open.assign(1, first);
        while (!open.empty()) {
            const Index t = open.back();
            open.pop_back();
            for (Index half = 3 * t; half < 3 * t + 3; ++half) {
                const Index other = mesh.twins[half] / 3;
                if (regionOf[other] == kNone && planeOf[other] == planeOf[first]) {
                    regionOf[other] = id;
                    sum += mesh.AreaVector(other);
                    open.push_back(other);
                }
            }
        }
        const double size = sum.Magnitude();
        regions.push_back({mesh.points[mesh.corners[planeOf[first]][0]], size > 0.0 ? sum / size : gp_Vec(0.0, 0.0, 1.0),
                           mesh.parts[first]});
    }
    return regions;
}

/// Makes a region of each triangle in the `bad` regions. False when there was nothing to take apart.
bool TakeApart(const ClosedMesh& mesh, const std::vector<char>& bad, std::vector<FlatRegion>& regions,
               std::vector<Index>& regionOf) {
    std::vector<char> reused(bad.size(), 0); // The first triangle keeps the number of its region
    bool any = false;
    for (Index t = 0; t < regionOf.size(); ++t) {
        const Index old = regionOf[t];
        if (old >= bad.size() || bad[old] == 0) {
            continue;
        }
        const gp_Vec area = mesh.AreaVector(t);
        const double size = area.Magnitude();
        const FlatRegion single{mesh.points[mesh.corners[t][0]], size > 0.0 ? area / size : regions[old].normal,
                                mesh.parts[t]};
        if (reused[old] == 0) {
            reused[old] = 1;
            regions[old] = single;
        } else {
            regionOf[t] = static_cast<Index>(regions.size());
            regions.push_back(single);
            any = true;
        }
    }
    return any;
}

/// The outlines of all regions, with the corners that are left out because the outline runs
/// straight through them.
class Outlines {
public:
    Outlines(const ClosedMesh& mesh, const std::vector<Index>& regionOf, bool straighten)
        : mesh_(mesh), regionOf_(regionOf), left_(mesh.points.size(), 0) {
        if (straighten) {
            LeaveOutStraightCorners();
        }
    }

    [[nodiscard]] bool OnOutline(Index half) const {
        return regionOf_[half / 3] != regionOf_[mesh_.twins[half] / 3];
    }

    /// The half-edge that follows on the outline of the same region.
    [[nodiscard]] Index Following(Index half) const {
        Index next = ClosedMesh::Next(half);
        while (!OnOutline(next)) {
            next = ClosedMesh::Next(mesh_.twins[next]);
        }
        return next;
    }

    [[nodiscard]] bool IsLeftOut(Index point) const { return left_[point] != 0; }

private:
    void LeaveOutStraightCorners() {
        std::vector<Index> degree(mesh_.points.size(), 0);
        std::vector<Index> outgoing(mesh_.points.size(), kNone);
        for (Index half = 0; half < mesh_.twins.size(); ++half) {
            if (OnOutline(half)) {
                ++degree[mesh_.From(half)];
                outgoing[mesh_.From(half)] = half;
            }
        }
        // Each side of the outline gives one outgoing half-edge, so two regions meet at degree 2.
        for (Index p = 0; p < mesh_.points.size(); ++p) {
            if (degree[p] == 2) {
                const Index before = mesh_.twins[Following(mesh_.twins[outgoing[p]])];
                left_[p] = IsBetween(p, mesh_.From(before), mesh_.To(outgoing[p])) ? 1 : 0;
            }
        }
        // Many small bends add up, so check each run of left out corners against its two ends.
        std::vector<Index> run;
        for (Index half = 0; half < mesh_.twins.size(); ++half) {
            if (!OnOutline(half) || IsLeftOut(mesh_.From(half)) || !IsLeftOut(mesh_.To(half))) {
                continue;
            }
            run.clear();
            Index at = half;
            while (IsLeftOut(mesh_.To(at))) {
                run.push_back(mesh_.To(at));
                at = Following(at);
            }
            const Index start = mesh_.From(half);
            const Index end = mesh_.To(at);
            if (start == end || !std::all_of(run.begin(), run.end(), [&](Index p) { return IsBetween(p, start, end); })) {
                for (const Index p : run) {
                    left_[p] = 0;
                }
            }
        }
    }

    [[nodiscard]] bool IsBetween(Index p, Index start, Index end) const {
        const gp_Vec whole(mesh_.points[start], mesh_.points[end]);
        const gp_Vec part(mesh_.points[start], mesh_.points[p]);
        const double length = whole.Magnitude();
        return length > mesh_.tolerance && part.Dot(whole) > 0.0 && part.Dot(whole) < length * length &&
               part.Crossed(whole).Magnitude() <= mesh_.tolerance * length;
    }

    const ClosedMesh& mesh_;
    const std::vector<Index>& regionOf_;
    std::vector<char> left_;
};

/// Builds faces that share their edges and corners.
class SolidBuilder {
public:
    SolidBuilder(const ClosedMesh& mesh, const std::vector<FlatRegion>& regions, const std::vector<Index>& regionOf)
        : mesh_(mesh), regions_(regions), regionOf_(regionOf), tolerances_(mesh.points.size(), Precision::Confusion()) {
        // A corner has to reach every plane that it lies on.
        for (Index half = 0; half < mesh.twins.size(); ++half) {
            const FlatRegion& region = regions[regionOf[half / 3]];
            const Index p = mesh.From(half);
            const double away = std::abs(gp_Vec(region.origin, mesh.points[p]).Dot(region.normal));
            tolerances_[p] = std::max(tolerances_[p], 1.01 * away);
        }
    }

    /// Null when the outlines do not form proper faces.
    [[nodiscard]] TopoDS_Shape Build(const std::vector<int>& owners, bool straighten) {
        const Outlines outlines(mesh_, regionOf_, straighten);
        vertices_.assign(mesh_.points.size(), TopoDS_Vertex());
        edges_.clear();
        std::vector<TopoDS_Shell> shells(owners.size());
        for (auto& shell : shells) {
            builder_.MakeShell(shell);
        }
        auto& faces = faces_;
        faces.assign(regions_.size(), TopoDS_Face());
        for (std::size_t i = 0; i < regions_.size(); ++i) {
            const FlatRegion& region = regions_[i];
            builder_.MakeFace(faces[i], new Geom_Plane(region.origin, gp_Dir(region.normal)), Precision::Confusion());
        }
        std::vector<char> used(mesh_.twins.size(), 0);
        for (Index half = 0; half < mesh_.twins.size(); ++half) {
            if (used[half] == 0 && outlines.OnOutline(half) && !AddOutline(half, outlines, used, faces[regionOf_[half / 3]])) {
                return {};
            }
        }
        for (const auto& [ends, edge] : edges_) {
            if (edge.uses != 2) {
                return {};
            }
        }
        for (std::size_t i = 0; i < regions_.size(); ++i) {
            builder_.Add(shells[static_cast<std::size_t>(regions_[i].part)], faces[i]);
        }

        std::vector<TopoDS_Solid> solids(owners.size());
        for (std::size_t part = 0; part < owners.size(); ++part) {
            shells[part].Closed(true);
            if (owners[part] < 0) {
                builder_.MakeSolid(solids[part]);
                builder_.Add(solids[part], shells[part]);
            }
        }
        std::vector<TopoDS_Solid> found;
        for (std::size_t part = 0; part < owners.size(); ++part) {
            if (owners[part] >= 0) {
                builder_.Add(solids[static_cast<std::size_t>(owners[part])], shells[part]);
            }
        }
        for (const auto& solid : solids) {
            if (!solid.IsNull()) {
                found.push_back(solid);
            }
        }
        if (found.size() == 1) {
            return found.front();
        }
        TopoDS_Compound all;
        builder_.MakeCompound(all);
        for (const auto& solid : found) {
            builder_.Add(all, solid);
        }
        return all;
    }

    /// The face of each region, from the last call of Build.
    [[nodiscard]] const std::vector<TopoDS_Face>& Faces() const { return faces_; }

private:
    struct SharedEdge {
        TopoDS_Edge edge;
        int uses = 0;
    };

    /// Follows one outline and adds it to the face. An outline that touches itself becomes several
    /// wires that each pass a corner only once.
    bool AddOutline(Index first, const Outlines& outlines, std::vector<char>& used, TopoDS_Face& face) {
        std::vector<Index> loop;
        std::unordered_map<Index, std::size_t> places;
        Index half = first;
        do {
            used[half] = 1;
            const Index p = mesh_.From(half);
            if (!outlines.IsLeftOut(p)) {
                if (const auto seen = places.find(p); seen != places.end()) {
                    const std::vector<Index> inner(loop.begin() + static_cast<std::ptrdiff_t>(seen->second), loop.end());
                    if (!AddWire(inner, face)) {
                        return false;
                    }
                    for (std::size_t i = seen->second; i < loop.size(); ++i) {
                        places.erase(loop[i]);
                    }
                    loop.resize(loop.size() - inner.size());
                }
                places[p] = loop.size();
                loop.push_back(p);
            }
            half = outlines.Following(half);
        } while (half != first);
        return AddWire(loop, face);
    }

    bool AddWire(const std::vector<Index>& loop, TopoDS_Face& face) {
        if (loop.size() < 3) {
            return false;
        }
        TopoDS_Wire wire;
        builder_.MakeWire(wire);
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const Index from = loop[i];
            const Index to = loop[(i + 1) % loop.size()];
            SharedEdge& shared = edges_[SideKey(from, to)];
            if (shared.uses == 0) {
                shared.edge = MakeEdge(from, to);
                builder_.Add(wire, shared.edge);
            } else {
                builder_.Add(wire, shared.edge.Reversed());
            }
            ++shared.uses;
        }
        wire.Closed(true);
        builder_.Add(face, wire);
        return true;
    }

    TopoDS_Edge MakeEdge(Index from, Index to) {
        const gp_Vec along(mesh_.points[from], mesh_.points[to]);
        TopoDS_Edge edge;
        builder_.MakeEdge(edge, new Geom_Line(mesh_.points[from], gp_Dir(along)),
                          std::max(tolerances_[from], tolerances_[to]));
        builder_.Add(edge, Vertex(from).Oriented(TopAbs_FORWARD));
        builder_.Add(edge, Vertex(to).Oriented(TopAbs_REVERSED));
        builder_.Range(edge, 0.0, along.Magnitude());
        return edge;
    }

    const TopoDS_Vertex& Vertex(Index p) {
        if (vertices_[p].IsNull()) {
            builder_.MakeVertex(vertices_[p], mesh_.points[p], tolerances_[p]);
        }
        return vertices_[p];
    }

    const ClosedMesh& mesh_;
    const std::vector<FlatRegion>& regions_;
    const std::vector<Index>& regionOf_;
    std::vector<double> tolerances_;
    std::vector<TopoDS_Vertex> vertices_;
    std::vector<TopoDS_Face> faces_;
    std::unordered_map<std::uint64_t, SharedEdge> edges_;
    BRep_Builder builder_;
};

bool HasValidCorners(const Triangles& mesh) {
    return !mesh.corners.empty() && mesh.points.size() < kNone / 4 && mesh.corners.size() < kNone / 4 &&
           std::all_of(mesh.corners.begin(), mesh.corners.end(), [&mesh](const auto& t) {
               return std::all_of(t.begin(), t.end(), [&mesh](Index i) { return i < mesh.points.size(); });
           });
}

bool IsMeshFace(const TopoDS_Shape& face) {
    TopLoc_Location place;
    return BRep_Tool::Surface(TopoDS::Face(face), place).IsNull();
}

/// The flat regions that no round one takes the place of, and the round ones. `origin` gets the number
/// in `flats` that each flat one had.
MixedRegions Mix(const std::vector<FlatRegion>& flats, const std::vector<Index>& flatOf, const std::vector<RoundRegion>& rounds,
                 std::vector<Index>& origin) {
    MixedRegions out;
    std::vector<Index> places(flats.size(), kNone);
    for (std::size_t i = 0; i < rounds.size(); ++i) {
        for (const Index facet : rounds[i].facets) {
            places[facet] = static_cast<Index>(i);
        }
    }
    origin.clear();
    const std::vector<Index> roundOf = places;
    for (Index f = 0; f < flats.size(); ++f) {
        if (roundOf[f] == kNone) {
            places[f] = static_cast<Index>(out.flats.size());
            out.flats.push_back(flats[f]);
            origin.push_back(f);
        }
    }
    out.rounds = rounds;
    out.regionOf.reserve(flatOf.size());
    for (const Index f : flatOf) {
        out.regionOf.push_back(places[f] + (roundOf[f] == kNone ? 0 : static_cast<Index>(out.flats.size())));
    }
    return out;
}

/// The solid with exact round faces where the mesh has some. Null when there are none, or when none
/// of them can be used.
TopoDS_Shape RoundedSolid(const ClosedMesh& mesh, std::vector<FlatRegion> flats, std::vector<Index> flatOf,
                          const std::vector<int>& owners, std::size_t maxFaces) {
    auto rounds = FindRoundRegions(mesh, flats, flatOf);
    constexpr int kRounds = 12;
    for (int round = 0; round < kRounds && !rounds.empty(); ++round) {
        std::vector<Index> origin;
        const auto regions = Mix(flats, flatOf, rounds, origin);
        const std::size_t flatCount = regions.flats.size();
        if (flatCount + rounds.size() > maxFaces) {
            return {};
        }
        auto built = BuildRoundSolid(mesh, regions, owners);
        if (!built.shape.IsNull()) {
            return built.shape;
        }
        // Round faces that do not work go back to their facets. So do those beside a flat face that
        // does not work, and only then the flat face itself.
        std::vector<char> drop(built.bad.begin() + static_cast<std::ptrdiff_t>(flatCount), built.bad.end());
        const auto any = [](const std::vector<char>& list) { return std::any_of(list.begin(), list.end(), [](char c) { return c != 0; }); };
        if (!any(built.bad)) {
            return {};
        }
        if (!any(drop)) {
            for (Index half = 0; half < mesh.twins.size(); ++half) {
                const Index here = regions.regionOf[half / 3];
                const Index there = regions.regionOf[mesh.twins[half] / 3];
                if (here < flatCount && there >= flatCount && built.bad[here] != 0) {
                    drop[there - flatCount] = 1;
                }
            }
        }
        if (any(drop)) {
            std::size_t kept = 0;
            for (std::size_t i = 0; i < rounds.size(); ++i) {
                if (drop[i] == 0) {
                    std::swap(rounds[kept++], rounds[i]);
                }
            }
            rounds.resize(kept);
            continue;
        }
        std::vector<char> bad(flats.size(), 0);
        for (std::size_t i = 0; i < flatCount; ++i) {
            bad[origin[i]] = built.bad[i];
        }
        if (!TakeApart(mesh, bad, flats, flatOf)) {
            return {};
        }
    }
    return {};
}

/// Joins corners up to `tolerance` apart, and makes the triangles of `mesh` neighbours. Closes gaps only
/// when `closed` is given. Returns why the mesh cannot be a solid, or nothing.
std::string JoinIntoClosedMesh(const Triangles& in, double tolerance, ClosedGaps* closed, ClosedMesh& mesh) {
    mesh.tolerance = tolerance;
    mesh.corners = JoinTriangles(in, mesh.tolerance, mesh.points);
    DropRepeatedTriangles(mesh.corners);
    if (mesh.corners.empty()) {
        return "The mesh is too small to be a solid";
    }
    const auto crowdedReason = [](std::size_t edges) {
        return "At " + std::to_string(edges) + " edges more than two triangles meet, so inside and outside are unclear";
    };
    SideCounts sides = FindTwins(mesh);
    if (sides.open > 0 && !closed) {
        return "The mesh has gaps (" + std::to_string(sides.open) + " open edges), so it does not enclose a volume";
    }
    if (sides.crowded > 0) {
        return crowdedReason(sides.crowded);
    }
    const char* const crossed = "The mesh crosses over itself, so inside and outside are unclear";
    if (!Orient(mesh)) {
        return crossed;
    }
    if (sides.open > 0) {
        if (auto reason = CloseGaps(mesh, *closed); !reason.empty()) {
            return reason;
        }
        sides = FindTwins(mesh);
        if (sides.open + sides.crowded > 0) {
            return crowdedReason(sides.open + sides.crowded);
        }
        if (!Orient(mesh)) {
            return crossed;
        }
    }
    return {};
}

/// The solid of a mesh whose sizes are only right up to `tolerance`
Result<Shape> SolidWithTolerance(const Triangles& in, double tolerance, std::size_t maxFaces, ClosedGaps* closed) {
    using Out = Result<Shape>;
    ClosedMesh mesh;
    if (auto reason = JoinIntoClosedMesh(in, tolerance, closed, mesh); !reason.empty()) {
        return Out::Failure(std::move(reason));
    }
    const auto owners = FindCavities(mesh);

    std::vector<Index> regionOf;
    auto regions = FindFlatRegions(mesh, regionOf);
    if (const TopoDS_Shape rounded = RoundedSolid(mesh, regions, regionOf, owners, maxFaces); !rounded.IsNull()) {
        return Out::Success(WrapShape(rounded));
    }
    // On a slightly bent surface, the outline of a flat region can come too close to itself. Such a
    // region goes back to its triangles, which can make its neighbours fail in turn.
    constexpr int kRounds = 4;
    for (int round = 0; round < kRounds; ++round) {
        if (regions.size() > maxFaces) {
            return Out::Failure("The solid would have " + std::to_string(regions.size()) + " faces, and the limit is " +
                                std::to_string(maxFaces));
        }
        SolidBuilder builder(mesh, regions, regionOf);
        std::vector<char> bad(regions.size(), 0);
        for (const bool straighten : {true, false}) {
            const TopoDS_Shape solid = builder.Build(owners, straighten);
            if (solid.IsNull()) {
                continue;
            }
            const BRepCheck_Analyzer check(solid, true);
            if (check.IsValid()) {
                return Out::Success(WrapShape(solid));
            }
            const auto& faces = builder.Faces();
            for (std::size_t i = 0; i < faces.size(); ++i) {
                bad[i] = bad[i] != 0 || !check.IsValid(faces[i]) ? 1 : 0;
            }
        }
        if (!TakeApart(mesh, bad, regions, regionOf)) {
            break;
        }
    }
    return Out::Failure("The surface of the mesh touches or crosses itself");
}

bool HasGaps(const Triangles& in, double tolerance) {
    ClosedMesh mesh;
    mesh.corners = JoinTriangles(in, tolerance, mesh.points);
    DropRepeatedTriangles(mesh.corners);
    return FindTwins(mesh).open > 0;
}

} // namespace

std::size_t EstimateFaces(const Triangles& in) {
    ClosedMesh mesh;
    ClosedGaps gaps;
    if (!HasValidCorners(in) || !JoinIntoClosedMesh(in, RoundingOf(in.points), &gaps, mesh).empty()) {
        return CountFlatGroups(in);
    }
    std::vector<Index> flatOf;
    auto flats = FindFlatRegions(mesh, flatOf);
    const auto rounds = FindRoundRegions(mesh, flats, flatOf); // Can split some of `flats`
    std::size_t faces = flats.size() + rounds.size();
    for (const auto& round : rounds) {
        faces -= round.facets.size();
    }
    return faces;
}

MeshFaces FindMeshFaces(const Triangles& in) {
    MeshFaces out;
    out.of.assign(in.corners.size(), -1);
    if (!HasValidCorners(in)) {
        return out;
    }
    ClosedMesh mesh;
    mesh.tolerance = RoundingOf(in.points);
    const auto joined = JoinPoints(in.points, mesh.tolerance, mesh.points);
    std::vector<std::size_t> origin; // Of each triangle with an area
    for (std::size_t t = 0; t < in.corners.size(); ++t) {
        const auto& [a, b, c] = in.corners[t];
        const std::array<Index, 3> corners{joined[a], joined[b], joined[c]};
        if (corners[0] != corners[1] && corners[1] != corners[2] && corners[2] != corners[0]) {
            mesh.corners.push_back(corners);
            origin.push_back(t);
        }
    }
    if (mesh.corners.empty()) {
        return out;
    }
    static_cast<void>(FindTwins(mesh));
    for (Index half = 0; half < mesh.twins.size(); ++half) {
        // A triangle is its own neighbour where no single other one follows, so that a search ends there.
        mesh.twins[half] = mesh.twins[half] == kNone ? half : mesh.twins[half];
    }
    mesh.parts.assign(mesh.corners.size(), 0);
    mesh.partCount = 1;
    std::vector<Index> flatOf;
    auto flats = FindFlatRegions(mesh, flatOf);
    const auto rounds = FindRoundRegions(mesh, flats, flatOf); // Can split some of `flats`
    std::vector<Index> places;
    const auto regions = Mix(flats, flatOf, rounds, places);
    out.kinds.assign(regions.flats.size(), MeshFaces::Kind::Plane);
    for (const auto& round : regions.rounds) {
        switch (round.surface.kind) {
        case RoundSurface::Kind::Cylinder: out.kinds.push_back(MeshFaces::Kind::Cylinder); break;
        case RoundSurface::Kind::Cone: out.kinds.push_back(MeshFaces::Kind::Cone); break;
        case RoundSurface::Kind::Sphere: out.kinds.push_back(MeshFaces::Kind::Ball); break;
        case RoundSurface::Kind::Torus: out.kinds.push_back(MeshFaces::Kind::Ring); break;
        }
    }
    for (std::size_t t = 0; t < origin.size(); ++t) {
        out.of[origin[t]] = static_cast<int>(regions.regionOf[t]);
    }
    return out;
}

Triangles JoinCorners(const Triangles& mesh) {
    Triangles out;
    if (!HasValidCorners(mesh)) {
        return out;
    }
    std::vector<gp_Pnt> points;
    out.corners = JoinTriangles(mesh, RoundingOf(mesh.points), points);
    out.points.reserve(points.size());
    for (const auto& p : points) {
        out.points.push_back({p.X(), p.Y(), p.Z()});
    }
    return out;
}

Result<Shape> MakeMeshShape(const Triangles& mesh) {
    if (!HasValidCorners(mesh)) {
        return Result<Shape>::Failure("The mesh has no triangles, or a triangle without a corner");
    }
    return Guarded("The mesh could not be stored", [&]() {
        // Corners that no triangle uses would make the body look larger than it is.
        std::vector<int> places(mesh.points.size(), 0);
        int used = 0;
        for (const auto& corners : mesh.corners) {
            for (const Index i : corners) {
                if (places[i] == 0) {
                    places[i] = ++used;
                }
            }
        }
        const Handle(Poly_Triangulation) data =
            new Poly_Triangulation(used, static_cast<int>(mesh.corners.size()), false);
        for (std::size_t i = 0; i < places.size(); ++i) {
            if (places[i] > 0) {
                data->SetNode(places[i], ToPoint(mesh.points[i]));
            }
        }
        for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
            const auto& [a, b, c] = mesh.corners[t];
            data->SetTriangle(static_cast<int>(t) + 1, Poly_Triangle(places[a], places[b], places[c]));
        }
        TopoDS_Face face;
        BRep_Builder().MakeFace(face, data);
        return Result<Shape>::Success(WrapShape(face));
    });
}

bool IsMesh(const Shape& shape) {
    if (shape.IsNull()) {
        return false;
    }
    for (TopExp_Explorer faces(UnwrapShape(shape), TopAbs_FACE); faces.More(); faces.Next()) {
        if (IsMeshFace(faces.Current())) {
            return true;
        }
    }
    return false;
}

Triangles TrianglesOf(const Shape& mesh) {
    Triangles out;
    if (mesh.IsNull()) {
        return out;
    }
    for (TopExp_Explorer faces(UnwrapShape(mesh), TopAbs_FACE); faces.More(); faces.Next()) {
        const TopoDS_Face face = TopoDS::Face(faces.Current());
        TopLoc_Location place;
        const auto data = IsMeshFace(face) ? BRep_Tool::Triangulation(face, place) : Handle(Poly_Triangulation)();
        if (data.IsNull()) {
            continue;
        }
        const gp_Trsf move = place.Transformation();
        const bool turned = (face.Orientation() == TopAbs_REVERSED) != move.IsNegative();
        const auto base = static_cast<Index>(out.points.size());
        for (int i = 1; i <= data->NbNodes(); ++i) {
            const gp_Pnt p = data->Node(i).Transformed(move);
            out.points.push_back({p.X(), p.Y(), p.Z()});
        }
        for (int i = 1; i <= data->NbTriangles(); ++i) {
            int a = 0;
            int b = 0;
            int c = 0;
            data->Triangle(i).Get(a, b, c);
            if (turned) {
                std::swap(b, c);
            }
            out.corners.push_back(
                {base + static_cast<Index>(a - 1), base + static_cast<Index>(b - 1), base + static_cast<Index>(c - 1)});
        }
    }
    return out;
}

Result<Shape> TransformedMesh(const Shape& mesh, const gp_Trsf& transform) {
    Triangles moved = TrianglesOf(mesh);
    for (auto& p : moved.points) {
        const gp_Pnt to = gp_Pnt(p.x, p.y, p.z).Transformed(transform);
        p = {to.X(), to.Y(), to.Z()};
    }
    if (transform.IsNegative()) {
        for (auto& t : moved.corners) {
            std::swap(t[1], t[2]); // Keeps the outside outside
        }
    }
    return MakeMeshShape(moved);
}

Shape WithoutMeshes(const Shape& shape) {
    if (!IsMesh(shape)) {
        return shape;
    }
    const TopoDS_Shape& source = UnwrapShape(shape);
    if (source.ShapeType() != TopAbs_COMPOUND) {
        return {};
    }
    TopoDS_Compound rest;
    BRep_Builder builder;
    builder.MakeCompound(rest);
    bool any = false;
    for (TopoDS_Iterator part(source); part.More(); part.Next()) {
        if (const Shape kept = WithoutMeshes(WrapShape(part.Value())); !kept.IsNull()) {
            builder.Add(rest, UnwrapShape(kept));
            any = true;
        }
    }
    return any ? WrapShape(rest) : Shape();
}

Result<Shape> SolidFromMesh(const Triangles& in, std::size_t maxFaces, ClosedGaps* closed) {
    using Out = Result<Shape>;
    if (closed) {
        *closed = {};
    }
    if (!HasValidCorners(in)) {
        return Out::Failure("The mesh has no triangles, or a triangle without a corner");
    }
    return Guarded("The mesh could not be turned into a solid", [&]() {
        // Programs that cut meshes leave tiny triangles behind, which fold over once they are
        // rounded. Joining corners that lie a little further apart takes those out. It also joins
        // seams that do not quite meet, so new triangles for a gap are the last thing to try.
        const double rounding = RoundingOf(in.points);
        auto result = Out::Failure({});
        for (const bool closeGaps : {false, true}) {
            auto first = Out::Failure({});
            for (const double wider : {1.0, 8.0, 64.0}) {
                ClosedGaps gaps;
                auto next = SolidWithTolerance(in, wider * rounding, maxFaces, closeGaps ? &gaps : nullptr);
                if (next) {
                    if (closed) {
                        *closed = gaps;
                    }
                    return next;
                }
                if (wider == 1.0) {
                    first = std::move(next);
                }
            }
            result = std::move(first);
            if (!closed || !HasGaps(in, rounding)) {
                break;
            }
        }
        return result;
    });
}

} // namespace spark3d::kernel
