// A net of four-sided faces over a mesh. The directions and places of the faces come from two smooth
// fields, as in Jakob et al., "Instant Field-Aligned Meshes" (2015). Unlike there, the net comes from
// pressing the triangles together step by step, so that it can never tear or grow into itself.
#include "topology.hpp"
#include "vectors.hpp"

#include "spark3d/meshedit/distance_field.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <algorithm>
#include <functional>
#include <iterator>
#include <limits>
#include <numeric>
#include <queue>
#include <tuple>
#include <unordered_set>

namespace spark3d::meshedit {
namespace {

using Index = std::uint32_t;
using Out = Result<QuadNet>;

enum class Place : unsigned char { Free, OnEdge, Fixed };

/// The points of the mesh, or of a coarser version of it, and what the fields need there.
struct Level {
    std::vector<Vec3> at, normal;
    std::vector<double> area;
    std::vector<Place> place;
    std::vector<Vec3> along; // The direction of the edge, of points on one
    std::vector<std::vector<std::pair<Index, double>>> next;
    std::vector<Index> up; // The point of the coarser level that stands for each one
    std::vector<Vec3> across; // The first direction of the faces
    std::vector<Vec3> corner; // A corner of the faces near the point
};

/// Turns two crosses, given by one arm each, to fit each other best.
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

/// A corner of the faces around a point, and which one it is.
struct Lattice {
    Vec3 at;
    int column = 0, row = 0;
};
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

struct Pair {
    Lattice a, b;
    double apart = std::numeric_limits<double>::max(); // Squared
};
/// The corners near two points that fit each other best.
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

/// Triangles that are pressed together until one point is left for each corner of the net.
class Press {
public:
    Press(const Triangles& mesh, const std::vector<std::uint64_t>& edges, const Level& fields, double length)
        : length_(length), points_(fields.corner), weight_(mesh.points.size(), 1.0), place_(fields.place), normal_(fields.normal),
          corners_(mesh.corners), alive_(mesh.corners.size(), true), around_(mesh.points.size()), kept_(edges.begin(), edges.end()) {
        for (std::size_t t = 0; t < corners_.size(); ++t) {
            for (const auto corner : corners_[t]) {
                around_[corner].push_back(static_cast<Index>(t));
            }
        }
    }

    /// Joins the points that share a corner of the net, and after that all that are still too close.
    void Run(const Level& fields) {
        std::vector<std::pair<double, std::uint64_t>> same;
        for (Index i = 0; i < fields.at.size(); ++i) {
            for (const auto& [j, weight] : fields.next[i]) {
                if (j < i) {
                    continue;
                }
                const auto [mine, other] = Match(fields.across[i], fields.normal[i], fields.across[j], fields.normal[j]);
                const auto fit = Closest(fields, i, fields.corner[i], mine, j, other, length_);
                if (fit.a.column == fit.b.column && fit.a.row == fit.b.row) {
                    same.emplace_back(fit.apart, EdgeKey(i, j));
                }
            }
        }
        std::sort(same.begin(), same.end());
        std::vector<Index> leads(points_.size());
        std::iota(leads.begin(), leads.end(), Index{0});
        const auto lead = [&](Index p) {
            while (leads[p] != p) {
                p = leads[p] = leads[leads[p]];
            }
            return p;
        };
        for (bool again = true; again;) {
            again = false;
            std::size_t left = 0;
            for (const auto& [apart, key] : same) {
                const Index a = lead(static_cast<Index>(key >> 32)), b = lead(static_cast<Index>(key & 0xffffffffu));
                if (a == b) {
                    continue;
                }
                if (const auto gone = Join(a, b); gone != kNone) {
                    leads[gone] = gone == a ? b : a;
                    again = true;
                } else {
                    same[left++] = {apart, key};
                }
            }
            same.resize(left);
        }
        for (int round = 0; round < 20 && JoinShort(); ++round) {
        }
        for (int round = 0; round < 10 && TurnFlat(); ++round) {
        }
        for (int round = 0; round < 5 && JoinShort(); ++round) {
        }
    }

    [[nodiscard]] QuadNet Take(const DistanceField& surface) {
        std::vector<int> number(points_.size(), -1);
        QuadNet net;
        std::vector<Place> place;
        for (std::size_t p = 0; p < points_.size(); ++p) {
            if (!around_[p].empty()) {
                number[p] = static_cast<int>(net.points.size());
                net.points.push_back(surface.NearestTo(points_[p]).point);
                place.push_back(place_[p]);
            }
        }
        const auto sides = Sides();
        // The side between two triangles goes when they make a good face with four corners.
        std::vector<std::tuple<double, Index, Index, std::uint64_t>> choices;
        for (const auto& [length, key] : sides) {
            const auto a = static_cast<Index>(key >> 32), b = static_cast<Index>(key & 0xffffffffu);
            Beside(a, b, beside_);
            if (kept_.count(key) > 0 || beside_.size() != 2) {
                continue;
            }
            const auto c = Third(beside_[0], a, b), d = Third(beside_[1], a, b);
            if (c != d) {
                choices.emplace_back(Bend({points_[a], points_[c], points_[b], points_[d]}), beside_[0], beside_[1], key);
            }
        }
        std::sort(choices.begin(), choices.end());
        std::vector<bool> used(corners_.size(), false);
        const auto merge = [&](double most) {
            for (const auto& [bend, first, second, key] : choices) {
                if (bend > most || used[first] || used[second]) {
                    continue;
                }
                used[first] = used[second] = true;
                const auto a = static_cast<Index>(key >> 32), b = static_cast<Index>(key & 0xffffffffu);
                const auto& c = corners_[first];
                std::size_t at = 0; // Where the shared side starts in the first triangle
                while (!((c[at] == a || c[at] == b) && (c[(at + 1) % 3] == a || c[(at + 1) % 3] == b))) {
                    ++at;
                }
                net.faces.push_back({number[c[at]], number[Third(second, a, b)], number[c[(at + 1) % 3]], number[c[(at + 2) % 3]]});
            }
        };
        merge(1.0);
        for (std::size_t t = 0; t < corners_.size(); ++t) {
            if (alive_[t] && !used[t]) {
                net.faces.push_back({number[corners_[t][0]], number[corners_[t][1]], number[corners_[t][2]]});
            }
        }
        for (const auto key : kept_) {
            const int a = number[key >> 32], b = number[key & 0xffffffffu];
            net.sharp.push_back({std::min(a, b), std::max(a, b)});
        }
        std::sort(net.sharp.begin(), net.sharp.end());
        DropDoubles(net, place);
        Even(net, place, surface);
        return net;
    }

private:
    static constexpr Index kNone = std::numeric_limits<Index>::max();

    /// 0 for a square, and 1 when a corner is straight or worse.
    static double Bend(const std::array<Vec3, 4>& p) {
        const Vec3 normal = Unit(Cross(p[2] - p[0], p[3] - p[1]));
        double most = 0.0;
        for (std::size_t i = 0; i < 4; ++i) {
            const Vec3 in = Unit(p[(i + 3) % 4] - p[i]), out = Unit(p[(i + 1) % 4] - p[i]);
            most = std::max(most, Dot(Cross(out, in), normal) <= 0.0 ? 2.0 : std::abs(Dot(in, out)));
        }
        return most;
    }

    void Beside(Index a, Index b, std::vector<Index>& out) const {
        out.clear();
        for (const auto t : around_[a]) {
            const auto& c = corners_[t];
            if (c[0] == b || c[1] == b || c[2] == b) {
                out.push_back(t);
            }
        }
    }

    [[nodiscard]] Index Third(Index t, Index a, Index b) const {
        const auto& c = corners_[t];
        return c[0] != a && c[0] != b ? c[0] : c[1] != a && c[1] != b ? c[1] : c[2];
    }

    void Neighbors(Index p, std::vector<Index>& out) const {
        out.clear();
        for (const auto t : around_[p]) {
            for (const auto corner : corners_[t]) {
                if (corner != p) {
                    out.push_back(corner);
                }
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
    }

    void Forget(Index point, Index triangle) {
        auto& list = around_[point];
        list.erase(std::remove(list.begin(), list.end(), triangle), list.end());
    }

    [[nodiscard]] std::vector<std::pair<double, std::uint64_t>> Sides() const {
        std::vector<std::pair<double, std::uint64_t>> sides;
        for (std::size_t t = 0; t < corners_.size(); ++t) {
            for (std::size_t i = 0; alive_[t] && i < 3; ++i) {
                const auto a = corners_[t][i], b = corners_[t][(i + 1) % 3];
                sides.emplace_back(Distance(points_[a], points_[b]), EdgeKey(a, b));
            }
        }
        std::sort(sides.begin(), sides.end());
        sides.erase(std::unique(sides.begin(), sides.end()), sides.end());
        return sides;
    }

    /// Makes one point of two, unless that would change what the surface is. Returns the one that is gone.
    Index Join(Index a, Index b) {
        Beside(a, b, beside_);
        if (beside_.empty()) {
            return kNone;
        }
        if (place_[a] > place_[b]) {
            std::swap(a, b); // `a` goes.
        }
        if (place_[a] == Place::Fixed || (place_[a] == Place::OnEdge && kept_.count(EdgeKey(a, b)) == 0)) {
            return kNone;
        }
        Neighbors(a, nearA_);
        Neighbors(b, nearB_);
        both_.clear();
        std::set_intersection(nearA_.begin(), nearA_.end(), nearB_.begin(), nearB_.end(), std::back_inserter(both_));
        if (both_.size() != beside_.size() || nearA_.size() + nearB_.size() < both_.size() + 5) {
            return kNone;
        }
        // Two pieces of an edge must not become one.
        for (const auto next : both_) {
            if (kept_.count(EdgeKey(a, next)) > 0 && kept_.count(EdgeKey(b, next)) > 0) {
                return kNone;
            }
        }
        for (const auto next : nearA_) {
            if (kept_.erase(EdgeKey(a, next)) > 0 && next != b) {
                kept_.insert(EdgeKey(b, next));
            }
        }
        if (place_[a] == place_[b]) {
            const double total = weight_[a] + weight_[b];
            points_[b] = (points_[a] * weight_[a] + points_[b] * weight_[b]) * (1.0 / total);
            weight_[b] = total;
            normal_[b] = Unit(normal_[a] + normal_[b]);
        }
        for (const auto t : beside_) {
            alive_[t] = false;
            for (const auto corner : corners_[t]) {
                if (corner != a) {
                    Forget(corner, t);
                }
            }
        }
        for (const auto t : around_[a]) {
            if (alive_[t]) {
                std::replace(corners_[t].begin(), corners_[t].end(), a, b);
                around_[b].push_back(t);
            }
        }
        around_[a].clear();
        return a;
    }

    bool JoinShort() {
        bool any = false;
        for (const auto& [length, key] : Sides()) {
            const auto a = static_cast<Index>(key >> 32), b = static_cast<Index>(key & 0xffffffffu);
            if (length > 0.5 * length_) {
                break;
            }
            if (Distance(points_[a], points_[b]) <= 0.5 * length_ && Join(a, b) != kNone) {
                any = true;
            }
        }
        return any;
    }

    /// Turns the long side of triangles that are nearly a line, or that face the wrong way.
    bool TurnFlat() {
        bool any = false;
        auto sides = Sides();
        for (auto side = sides.rbegin(); side != sides.rend(); ++side) {
            const auto a = static_cast<Index>(side->second >> 32), b = static_cast<Index>(side->second & 0xffffffffu);
            Beside(a, b, beside_);
            if (kept_.count(side->second) > 0 || beside_.size() != 2) {
                continue;
            }
            auto first = beside_[0], second = beside_[1];
            const auto runs = [&](Index t) {
                const auto& c = corners_[t];
                return (c[0] == a && c[1] == b) || (c[1] == a && c[2] == b) || (c[2] == a && c[0] == b);
            };
            if (!runs(first)) {
                std::swap(first, second);
            }
            const auto c = Third(first, a, b), d = Third(second, a, b);
            if (c == d) {
                continue;
            }
            Neighbors(c, nearA_);
            if (std::binary_search(nearA_.begin(), nearA_.end(), d)) {
                continue;
            }
            const auto worth = [&](Index p, Index q, Index r) {
                const Vec3 area = AreaVector(points_[p], points_[q], points_[r]);
                const double longest = std::max({Distance(points_[p], points_[q]), Distance(points_[q], points_[r]), Distance(points_[r], points_[p])});
                return Dot(area, Unit(normal_[p] + normal_[q] + normal_[r])) / std::max(longest * longest, 1.0e-300);
            };
            const double now = std::min(worth(a, b, c), worth(b, a, d)), then = std::min(worth(a, d, c), worth(d, b, c));
            // Both ways to divide a square are as good.
            if (now > 0.17 || then < now + 0.03) {
                continue;
            }
            corners_[first] = {a, d, c};
            corners_[second] = {d, b, c};
            Forget(b, first);
            Forget(a, second);
            around_[d].push_back(first);
            around_[c].push_back(second);
            any = true;
        }
        return any;
    }

    /// Makes one face of two that share two sides.
    static void DropDoubles(QuadNet& net, std::vector<Place>& place) {
        for (bool again = true; again;) {
            again = false;
            std::vector<std::vector<std::size_t>> at(net.points.size());
            for (std::size_t f = 0; f < net.faces.size(); ++f) {
                for (const int p : net.faces[f]) {
                    at[static_cast<std::size_t>(p)].push_back(f);
                }
            }
            std::vector<bool> touched(net.faces.size(), false), gone(net.faces.size(), false), loose(net.points.size(), false);
            for (std::size_t p = 0; p < at.size(); ++p) {
                if (at[p].size() != 2 || place[p] != Place::Free || touched[at[p][0]] || touched[at[p][1]]) {
                    continue;
                }
                auto& first = net.faces[at[p][0]];
                auto& second = net.faces[at[p][1]];
                const auto turn = [&](std::vector<int>& face) {
                    std::rotate(face.begin(), std::find(face.begin(), face.end(), static_cast<int>(p)), face.end());
                };
                turn(first);
                turn(second);
                // Around the point, each face ends where the other one begins.
                if (first.size() + second.size() < 7 || first[1] != second.back() || second[1] != first.back()) {
                    continue;
                }
                std::vector<int> joined(first.begin() + 1, first.end());
                joined.insert(joined.end(), second.begin() + 2, second.end() - 1);
                auto sorted = joined;
                std::sort(sorted.begin(), sorted.end());
                if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) {
                    continue;
                }
                touched[at[p][0]] = touched[at[p][1]] = true;
                first = joined;
                gone[at[p][1]] = true;
                loose[p] = again = true;
            }
            if (!again) {
                return;
            }
            std::vector<std::vector<int>> faces;
            for (std::size_t f = 0; f < net.faces.size(); ++f) {
                if (!gone[f]) {
                    faces.push_back(std::move(net.faces[f]));
                }
            }
            net.faces = std::move(faces);
            std::vector<int> number(net.points.size());
            std::size_t kept = 0;
            for (std::size_t p = 0; p < net.points.size(); ++p) {
                number[p] = static_cast<int>(kept);
                if (!loose[p]) {
                    net.points[kept] = net.points[p];
                    place[kept++] = place[p];
                }
            }
            net.points.resize(kept);
            place.resize(kept);
            for (auto& face : net.faces) {
                for (int& p : face) {
                    p = number[static_cast<std::size_t>(p)];
                }
            }
            for (auto& edge : net.sharp) {
                edge = {number[static_cast<std::size_t>(edge[0])], number[static_cast<std::size_t>(edge[1])]};
            }
        }
    }

    /// Spreads the points evenly over the surface.
    static void Even(QuadNet& net, const std::vector<Place>& place, const DistanceField& surface) {
        std::vector<std::vector<std::size_t>> next(net.points.size());
        for (const auto& face : net.faces) {
            for (std::size_t i = 0; i < face.size(); ++i) {
                const auto a = static_cast<std::size_t>(face[i]), b = static_cast<std::size_t>(face[(i + 1) % face.size()]);
                next[a].push_back(b);
                next[b].push_back(a);
            }
        }
        for (int round = 0; round < 6; ++round) {
            const auto before = net.points;
            for (std::size_t p = 0; p < before.size(); ++p) {
                if (place[p] != Place::Free || next[p].empty()) {
                    continue;
                }
                Vec3 sum{};
                for (const auto q : next[p]) {
                    sum = sum + before[q];
                }
                const Vec3 middle = sum * (1.0 / static_cast<double>(next[p].size()));
                net.points[p] = surface.NearestTo((before[p] + middle) * 0.5).point;
            }
        }
    }

    double length_;
    std::vector<Vec3> points_;
    std::vector<double> weight_;
    std::vector<Place> place_;
    std::vector<Vec3> normal_;
    std::vector<std::array<Index, 3>> corners_;
    std::vector<bool> alive_;
    std::vector<std::vector<Index>> around_;
    std::unordered_set<std::uint64_t> kept_;
    std::vector<Index> beside_, nearA_, nearB_, both_;
};

} // namespace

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
