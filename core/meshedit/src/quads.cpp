#include "topology.hpp"

#include "quad_parts.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <queue>
#include <tuple>
#include <utility>
#include <vector>

// A net of four-sided faces over a mesh. The directions and places of the faces come from two smooth
// fields, as in Jakob et al., "Instant Field-Aligned Meshes" (2015). Unlike there, the net comes from
// pressing the triangles together step by step, so that it can never tear or grow into itself.
namespace spark3d::meshedit::quad_mesh {

namespace {

using Out = Result<QuadNet>;

/// The corners around `middle`, of the faces with a corner at `corner`.
std::array<Lattice, 4> CornersAround(const Vec3& corner, const Vec3& across, const Vec3& normal, const Vec3& middle, double length) {
    const Vec3 up = Cross(normal, across), way = middle - corner;
    const double column = std::floor(Dot(way, across) / length), row = std::floor(Dot(way, up) / length);
    std::array<Lattice, 4> out;
    for (std::size_t i = 0; i < 4; ++i) {
        const double c = column + static_cast<double>(i % 2), r = row + static_cast<double>(i / 2);
        out[i] = {corner + across * (c * length) + up * (r * length), static_cast<int>(c), static_cast<int>(r)};
    }
    return out;
}

/// A point close to both, on both tangent planes.
Vec3 Between(const Vec3& a, const Vec3& normalA, const Vec3& b, const Vec3& normalB) {
    const double aa = Dot(normalA, a), ab = Dot(normalA, b), ba = Dot(normalB, a), bb = Dot(normalB, b);
    const double both = Dot(normalA, normalB), scale = 1.0 / (1.0 - both * both + 1.0e-4);
    const double first = 2.0 * (ab - aa - both * (ba - bb)) * scale, second = 2.0 * (ba - bb - both * (ab - aa)) * scale;
    return (a + b) * 0.5 - (normalA * first + normalB * second) * 0.25;
}

void EvenDirections(Level& level, int rounds) {
    for (int round = 0; round < rounds; ++round) {
        for (Index i = 0; i < level.at.size(); ++i) {
            if (level.place[i] == Place::OnEdge) {
                continue;
            }
            Vec3 sum = level.across[i];
            double total = 0.0;
            for (const auto& [j, weight] : level.next[i]) {
                const auto [mine, other] = Match(sum, level.normal[i], level.across[j], level.normal[j]);
                Vec3 mixed = mine * total + other * weight;
                mixed = mixed - level.normal[i] * Dot(mixed, level.normal[i]);
                total += weight;
                if (Length(mixed) > 1.0e-12) {
                    sum = Unit(mixed);
                }
            }
            level.across[i] = sum;
        }
    }
}

/// Puts the corner of a point on an edge onto that edge.
void Hold(Level& level, Index i) {
    if (level.place[i] == Place::Fixed) {
        level.corner[i] = level.at[i];
    } else if (level.place[i] == Place::OnEdge) {
        level.corner[i] = level.at[i] + level.along[i] * Dot(level.corner[i] - level.at[i], level.along[i]);
    }
}

void EvenCorners(Level& level, int rounds, double length) {
    for (int round = 0; round < rounds; ++round) {
        for (Index i = 0; i < level.at.size(); ++i) {
            if (level.place[i] == Place::Fixed) {
                continue;
            }
            const Vec3 &at = level.at[i], &normal = level.normal[i], &across = level.across[i];
            Vec3 sum = level.corner[i];
            double total = 0.0;
            for (const auto& [j, weight] : level.next[i]) {
                // A point on an edge listens to that edge.
                const double counts = level.place[i] == Place::OnEdge && level.place[j] != Place::Free ? 100.0 * weight : weight;
                const auto fit = Closest(level, i, sum, across, j, level.across[j], length);
                sum = (fit.a.at * total + fit.b.at * counts) * (1.0 / (total + counts));
                total += counts;
                sum = sum - normal * Dot(normal, sum - at);
            }
            const Vec3 up = Cross(normal, across), way = at - sum;
            level.corner[i] = sum + across * (std::round(Dot(way, across) / length) * length) +
                              up * (std::round(Dot(way, up) / length) * length);
            Hold(level, i);
        }
    }
}

/// Joins points two by two. Points on an edge stay in charge of the pair.
Level Coarser(Level& fine) {
    struct Choice {
        double fit;
        Index a, b;
    };
    std::vector<Choice> choices;
    for (Index i = 0; i < fine.at.size(); ++i) {
        for (const auto& [j, weight] : fine.next[i]) {
            if (i < j) {
                const double ratio = fine.area[i] > fine.area[j] ? fine.area[j] / fine.area[i] : fine.area[i] / fine.area[j];
                choices.push_back({Dot(fine.normal[i], fine.normal[j]) * ratio, i, j});
            }
        }
    }
    std::sort(choices.begin(), choices.end(), [](const Choice& a, const Choice& b) {
        return std::tie(b.fit, a.a, a.b) < std::tie(a.fit, b.a, b.b);
    });
    constexpr Index kNone = std::numeric_limits<Index>::max();
    Level out;
    fine.up.assign(fine.at.size(), kNone);
    const auto add = [&](Index a, Index b) {
        const Index lead = fine.place[a] >= fine.place[b] ? a : b;
        const double total = fine.area[a] + (a == b ? 0.0 : fine.area[b]);
        const bool held = fine.place[lead] != Place::Free;
        const Vec3 normal = Unit(fine.normal[a] * fine.area[a] + fine.normal[b] * fine.area[b]);
        out.at.push_back(held || a == b ? fine.at[lead] : (fine.at[a] * fine.area[a] + fine.at[b] * fine.area[b]) * (1.0 / total));
        out.normal.push_back(held || Length(normal) < 0.5 ? fine.normal[lead] : normal);
        out.area.push_back(total);
        out.place.push_back(fine.place[lead]);
        out.along.push_back(fine.along[lead]);
        out.across.push_back(fine.across[lead]);
        out.corner.push_back(fine.corner[lead]);
        fine.up[a] = fine.up[b] = static_cast<Index>(out.at.size() - 1);
    };
    for (const auto& choice : choices) {
        if (fine.up[choice.a] == kNone && fine.up[choice.b] == kNone) {
            add(choice.a, choice.b);
        }
    }
    for (Index i = 0; i < fine.at.size(); ++i) {
        if (fine.up[i] == kNone) {
            add(i, i);
        }
    }
    out.next.resize(out.at.size());
    for (Index i = 0; i < fine.at.size(); ++i) {
        for (const auto& [j, weight] : fine.next[i]) {
            if (fine.up[i] != fine.up[j]) {
                out.next[fine.up[i]].emplace_back(fine.up[j], weight);
            }
        }
    }
    for (auto& next : out.next) {
        std::sort(next.begin(), next.end());
        std::size_t kept = 0;
        for (std::size_t i = 0; i < next.size(); ++i) {
            if (kept > 0 && next[kept - 1].first == next[i].first) {
                next[kept - 1].second += next[i].second;
            } else {
                next[kept++] = next[i];
            }
        }
        next.resize(kept);
    }
    return out;
}

/// The finest level, from the triangles.
Level LevelOver(const Triangles& mesh, const std::vector<std::uint64_t>& edges) {
    const std::size_t n = mesh.points.size();
    Level out;
    out.at = mesh.points;
    out.normal.assign(n, {});
    out.area.assign(n, 0.0);
    out.place.assign(n, Place::Free);
    out.along.assign(n, {});
    for (const auto& c : mesh.corners) {
        const Vec3 area = AreaVector(mesh.points[c[0]], mesh.points[c[1]], mesh.points[c[2]]);
        for (const auto p : c) {
            out.normal[p] = out.normal[p] + area;
            out.area[p] += Length(area) / 3.0;
        }
    }
    std::vector<std::vector<Index>> ends(n);
    for (const auto key : edges) {
        const auto a = static_cast<Index>(key >> 32), b = static_cast<Index>(key & 0xffffffffu);
        ends[a].push_back(b);
        ends[b].push_back(a);
    }
    out.across.resize(n);
    for (std::size_t p = 0; p < n; ++p) {
        Vec3& normal = out.normal[p] = Unit(out.normal[p]);
        if (Length(normal) < 0.5) {
            normal = {0, 0, 1};
        }
        out.area[p] = std::max(out.area[p], 1.0e-300);
        Vec3 across = std::abs(normal.x) < 0.7 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        if (!ends[p].empty()) {
            const Vec3 first = Unit(mesh.points[ends[p][0]] - mesh.points[p]);
            const Vec3 last = Unit(mesh.points[p] - mesh.points[ends[p].back()]);
            // Where an edge turns a corner, or several meet, a corner of the net has to be.
            const bool straight = ends[p].size() == 2 && Dot(first, last) > 0.8;
            out.place[p] = straight ? Place::OnEdge : Place::Fixed;
            across = straight ? Unit(first + last) : first;
            out.along[p] = across;
        }
        const Vec3 flat = Unit(across - normal * Dot(across, normal));
        out.across[p] = Length(flat) > 0.5 ? flat : Unit(Cross(normal, std::abs(normal.x) < 0.7 ? Vec3{1, 0, 0} : Vec3{0, 1, 0}));
        if (out.place[p] == Place::OnEdge) {
            out.along[p] = out.across[p];
        }
    }
    out.corner = out.at;
    out.next.resize(n);
    for (const auto& side : SidesOf(mesh)) {
        out.next[side.from].emplace_back(side.to, 1.0);
        out.next[side.to].emplace_back(side.from, 1.0);
    }
    for (auto& next : out.next) {
        std::sort(next.begin(), next.end());
        next.erase(std::unique(next.begin(), next.end()), next.end());
    }
    return out;
}

/// Finds both fields, from the coarsest level to the finest.
Level FieldsOver(const Triangles& mesh, const std::vector<std::uint64_t>& edges, double length) {
    std::vector<Level> levels{LevelOver(mesh, edges)};
    while (levels.back().at.size() > 40 && levels.size() < 30) {
        const std::size_t before = levels.back().at.size();
        auto next = Coarser(levels.back());
        if (next.at.size() * 10 > before * 9) {
            break;
        }
        levels.push_back(std::move(next));
    }
    for (std::size_t l = levels.size(); l-- > 0;) {
        EvenDirections(levels[l], 12);
        if (l > 0) {
            auto& fine = levels[l - 1];
            for (std::size_t p = 0; p < fine.at.size(); ++p) {
                const Vec3& across = levels[l].across[fine.up[p]];
                const Vec3 flat = Unit(across - fine.normal[p] * Dot(across, fine.normal[p]));
                if (fine.place[p] != Place::OnEdge && Length(flat) > 0.5) {
                    fine.across[p] = flat;
                }
            }
        }
    }
    for (std::size_t l = levels.size(); l-- > 0;) {
        EvenCorners(levels[l], 12, length);
        if (l > 0) {
            auto& fine = levels[l - 1];
            for (Index p = 0; p < fine.at.size(); ++p) {
                const Vec3& corner = levels[l].corner[fine.up[p]];
                fine.corner[p] = corner - fine.normal[p] * Dot(corner - fine.at[p], fine.normal[p]);
                Hold(fine, p);
            }
        }
    }
    return std::move(levels.front());
}

/// How many places of the net are not like a grid.
std::size_t Odd(const QuadNet& net) {
    std::vector<int> around(net.points.size(), 0);
    std::size_t odd = 0;
    for (const auto& face : net.faces) {
        odd += face.size() == 4 ? 0 : 1;
        for (const int p : face) {
            ++around[static_cast<std::size_t>(p)];
        }
    }
    return odd + static_cast<std::size_t>(std::count_if(around.begin(), around.end(), [](int count) { return count != 4; }));
}

/// Finds the corners again, from the edges inwards. This fits better where most of the mesh is flat.
void SpreadFromEdges(Level& level, double length) {
    using Entry = std::pair<double, Index>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    std::vector<double> far(level.at.size(), std::numeric_limits<double>::max());
    std::vector<bool> done(level.at.size(), false);
    for (Index i = 0; i < level.at.size(); ++i) {
        if (level.place[i] != Place::Free) {
            far[i] = 0.0;
            open.emplace(0.0, i);
        }
    }
    while (!open.empty()) {
        const Index i = open.top().second;
        open.pop();
        if (done[i]) {
            continue;
        }
        if (level.place[i] == Place::Free) {
            Vec3 sum = level.at[i];
            double total = 0.0;
            for (const auto& [j, weight] : level.next[i]) {
                if (!done[j]) {
                    continue;
                }
                const auto fit = Closest(level, i, sum, level.across[i], j, level.across[j], length);
                sum = total == 0.0 ? fit.b.at : (fit.a.at * total + fit.b.at) * (1.0 / (total + 1.0));
                total += 1.0;
                sum = sum - level.normal[i] * Dot(level.normal[i], sum - level.at[i]);
            }
            level.corner[i] = sum;
        }
        done[i] = true;
        for (const auto& [j, weight] : level.next[i]) {
            const double next = far[i] + Distance(level.at[i], level.at[j]);
            if (!done[j] && next < far[j]) {
                far[j] = next;
                open.emplace(next, j);
            }
        }
    }
    EvenCorners(level, 12, length);
}

} // namespace

std::pair<Vec3, Vec3> Match(const Vec3& a, const Vec3& normalA, const Vec3& b, const Vec3& normalB) {
    const std::array<Vec3, 2> armsA{a, Cross(normalA, a)}, armsB{b, Cross(normalB, b)};
    double best = -1.0;
    std::size_t i = 0, j = 0;
    for (std::size_t k = 0; k < 4; ++k) {
        const double fit = std::abs(Dot(armsA[k / 2], armsB[k % 2]));
        if (fit > best) {
            best = fit;
            i = k / 2;
            j = k % 2;
        }
    }
    return {armsA[i], armsB[j] * (Dot(armsA[i], armsB[j]) < 0.0 ? -1.0 : 1.0)};
}

Pair Closest(const Level& level, Index i, const Vec3& cornerI, const Vec3& acrossI, Index j, const Vec3& acrossJ, double length) {
    const Vec3 middle = Between(level.at[i], level.normal[i], level.at[j], level.normal[j]);
    Pair best;
    for (const auto& a : CornersAround(cornerI, acrossI, level.normal[i], middle, length)) {
        for (const auto& b : CornersAround(level.corner[j], acrossJ, level.normal[j], middle, length)) {
            const Vec3 way = a.at - b.at;
            if (const double apart = Dot(way, way); apart < best.apart) {
                best = {a, b, apart};
            }
        }
    }
    return best;
}

} // namespace spark3d::meshedit::quad_mesh

namespace spark3d::meshedit {

using namespace quad_mesh;

Out QuadsOver(const Triangles& mesh, int faces, bool keepEdges) {
    const auto ready = Ready(mesh);
    if (!ready) {
        return Out::Failure(ready.error);
    }
    if (faces < 6 || faces > 20000) {
        return Out::Failure("Enter a number of faces from 6 to 20000");
    }
    const auto check = CheckMesh(ready.value);
    if (check.badEdges > 0 || check.turnedEdges > 0) {
        return Out::Failure("The mesh has flaws. Repair it first");
    }
    double area = 0.0;
    for (const auto& c : ready.value.corners) {
        area += Length(AreaVector(ready.value.points[c[0]], ready.value.points[c[1]], ready.value.points[c[2]]));
    }
    const double length = std::sqrt(area / faces);
    const auto fine = Remesh(ready.value, {length / 4.0, 6, keepEdges, false, true});
    const auto edges = SharpEdges(fine, keepEdges);
    const DistanceField surface(ready.value);
    // Whether the faces meet well depends a lot on how their size fits, so a few sizes get a try.
    QuadNet net;
    std::size_t least = std::numeric_limits<std::size_t>::max();
    for (const double scale : {1.0, 0.96, 1.04}) {
        if (scale != 1.0 && (least == 0 || faces > 800)) {
            break; // Large nets take seconds.
        }
        auto fields = FieldsOver(fine, edges, length * scale);
        for (const bool spread : {false, true}) {
            if (spread) {
                if (edges.empty()) {
                    break;
                }
                SpreadFromEdges(fields, length * scale);
            }
            Press press(fine, edges, fields, length * scale);
            press.Run(fields);
            auto next = press.Take(surface);
            if (const auto odd = Odd(next); odd < least) {
                least = odd;
                net = std::move(next);
            }
        }
    }
    if (net.faces.size() < 4) {
        return Out::Failure("The mesh is too small for that few faces");
    }
    return Out::Success(std::move(net));
}

} // namespace spark3d::meshedit
