#include "mesh_shape_parts.hpp"
#include "occt_helpers.hpp"

#include <Precision.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numeric>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// Joins loose triangles and closes small gaps between them.
namespace spark3d::kernel::mesh_parts {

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

} // namespace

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

} // namespace spark3d::kernel::mesh_parts

namespace spark3d::kernel {

using namespace mesh_parts;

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

double RoundingOf(const std::vector<Vec3>& points) {
    double reach = 0.0;
    for (const auto& p : points) {
        reach = std::max({reach, std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    }
    return std::max(1.0e-6 * reach, 2.0 * Precision::Confusion());
}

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

} // namespace spark3d::kernel
