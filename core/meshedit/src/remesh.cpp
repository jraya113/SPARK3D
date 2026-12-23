#include "topology.hpp"
#include "vectors.hpp"

#include "spark3d/meshedit/distance_field.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <algorithm>
#include <iterator>
#include <memory>
#include <unordered_set>

namespace spark3d::meshedit {
namespace {

using Index = std::uint32_t;

/// Triangles whose neighbors can be found while they change. Follows Botsch and Kobbelt, "A Remeshing
/// Approach to Multiresolution Modeling": split long sides, remove short ones, turn sides so that
/// corners have about six neighbors, and even out the points.
class Remesher {
public:
    Remesher(const Triangles& mesh, const RemeshOptions& options)
        : options_(options), points_(mesh.points), corners_(mesh.corners), alive_(mesh.corners.size(), true),
          around_(mesh.points.size()) {
        for (std::size_t t = 0; t < corners_.size(); ++t) {
            for (const auto corner : corners_[t]) {
                around_[corner].push_back(static_cast<Index>(t));
            }
        }
        const auto sharp = SharpEdges(mesh, options.keepEdges);
        kept_.insert(sharp.begin(), sharp.end());
        if (options.follow) {
            surface_ = std::make_unique<DistanceField>(mesh);
        }
        MarkPoints();
    }

    void Run() {
        for (int pass = 0; pass < options_.passes; ++pass) {
            Split();
            Collapse();
            Flip();
            Relax();
        }
    }

    [[nodiscard]] Triangles Take() const {
        Triangles out;
        out.points = points_;
        for (std::size_t t = 0; t < corners_.size(); ++t) {
            if (alive_[t]) {
                out.corners.push_back(corners_[t]);
            }
        }
        return WithoutLoosePoints(out);
    }

private:
    enum class Place : unsigned char { Free, OnEdge, Fixed };

    void MarkPoints() {
        std::vector<std::array<Index, 2>> ends(points_.size());
        std::vector<int> count(points_.size(), 0);
        for (const auto key : kept_) {
            const auto a = static_cast<Index>(key >> 32), b = static_cast<Index>(key & 0xffffffffu);
            for (const auto& [from, to] : {std::pair{a, b}, std::pair{b, a}}) {
                if (count[from] < 2) {
                    ends[from][static_cast<std::size_t>(count[from])] = to;
                }
                ++count[from];
            }
        }
        place_.assign(points_.size(), Place::Free);
        for (std::size_t p = 0; p < points_.size(); ++p) {
            if (count[p] == 0) {
                continue;
            }
            // Where an edge turns a corner, or several meet, the point has to stay.
            const bool straight = count[p] == 2 && Dot(Unit(points_[ends[p][0]] - points_[p]),
                                                       Unit(points_[p] - points_[ends[p][1]])) > 0.8;
            place_[p] = straight ? Place::OnEdge : Place::Fixed;
        }
    }

    [[nodiscard]] bool Kept(Index a, Index b) const { return kept_.count(EdgeKey(a, b)) > 0; }

    /// The triangles at a side.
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

    void Split() {
        const double longest = options_.length * 4.0 / 3.0;
        bool again = true;
        for (int round = 0; again && round < 12; ++round) {
            again = false;
            auto sides = Sides();
            for (auto side = sides.rbegin(); side != sides.rend() && side->first > longest; ++side) {
                const auto a = static_cast<Index>(side->second >> 32), b = static_cast<Index>(side->second & 0xffffffffu);
                const bool kept = Kept(a, b);
                if (kept && options_.keepRims) {
                    continue;
                }
                Beside(a, b, beside_);
                if (beside_.empty()) {
                    continue;
                }
                const auto middle = static_cast<Index>(points_.size());
                points_.push_back((points_[a] + points_[b]) * 0.5);
                around_.emplace_back();
                place_.push_back(kept ? Place::OnEdge : Place::Free);
                if (kept) {
                    kept_.erase(side->second);
                    kept_.insert(EdgeKey(a, middle));
                    kept_.insert(EdgeKey(middle, b));
                }
                for (const auto t : beside_) {
                    const auto fresh = static_cast<Index>(corners_.size());
                    auto other = corners_[t];
                    const auto third = Third(t, a, b);
                    std::replace(other.begin(), other.end(), a, middle);
                    std::replace(corners_[t].begin(), corners_[t].end(), b, middle);
                    corners_.push_back(other);
                    alive_.push_back(true);
                    Forget(b, t);
                    around_[b].push_back(fresh);
                    around_[third].push_back(fresh);
                    around_[middle].push_back(t);
                    around_[middle].push_back(fresh);
                }
                again = true;
            }
            if (corners_.size() > 2 * kMaxTriangles) {
                return;
            }
        }
    }

    void Collapse() {
        const double shortest = options_.length * 0.8, longest = options_.length * 4.0 / 3.0;
        std::vector<Index> nearA, nearB, both;
        for (const auto& [length, key] : Sides()) {
            if (length >= shortest) {
                break;
            }
            auto a = static_cast<Index>(key >> 32), b = static_cast<Index>(key & 0xffffffffu);
            Beside(a, b, beside_);
            if (beside_.empty() || Distance(points_[a], points_[b]) >= shortest) {
                continue;
            }
            const bool kept = Kept(a, b);
            // `a` goes to `b`, so it must be the one that may move.
            if (place_[a] > place_[b]) {
                std::swap(a, b);
            }
            if (place_[a] == Place::Fixed || (place_[a] == Place::OnEdge && (!kept || options_.keepRims))) {
                continue;
            }
            Neighbors(a, nearA);
            Neighbors(b, nearB);
            both.clear();
            std::set_intersection(nearA.begin(), nearA.end(), nearB.begin(), nearB.end(), std::back_inserter(both));
            if (both.size() != beside_.size()) {
                continue; // Would press two layers together
            }
            const Vec3 target = place_[a] == place_[b] && place_[a] == Place::Free ? (points_[a] + points_[b]) * 0.5
                                                                                   : points_[b];
            const auto spoils = [&](Index moved, Index other) {
                return std::any_of(around_[moved].begin(), around_[moved].end(), [&](Index t) {
                    const auto& c = corners_[t];
                    if (c[0] == other || c[1] == other || c[2] == other) {
                        return false;
                    }
                    std::array<Vec3, 3> now{points_[c[0]], points_[c[1]], points_[c[2]]}, then = now;
                    for (std::size_t i = 0; i < 3; ++i) {
                        if (c[i] == moved) {
                            then[i] = target;
                        } else if (Distance(points_[c[i]], target) > longest) {
                            return true;
                        }
                    }
                    const Vec3 before = AreaVector(now[0], now[1], now[2]), after = AreaVector(then[0], then[1], then[2]);
                    return Dot(Unit(before), Unit(after)) < 0.5 || Length(after) <= 0.0;
                });
            };
            if (spoils(a, b) || spoils(b, a)) {
                continue;
            }
            // The rest of a kept edge goes along with `a`.
            for (const auto next : nearA) {
                const auto old = kept_.find(EdgeKey(a, next));
                if (old != kept_.end()) {
                    kept_.erase(old);
                    if (next != b) {
                        kept_.insert(EdgeKey(b, next));
                    }
                }
            }
            points_[b] = target;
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
        }
    }

    void Flip() {
        std::vector<Index> near;
        const auto wanted = [&](Index p) { return place_[p] == Place::Free ? 6 : 4; };
        for (const auto& [length, key] : Sides()) {
            const auto a = static_cast<Index>(key >> 32), b = static_cast<Index>(key & 0xffffffffu);
            if (Kept(a, b)) {
                continue;
            }
            Beside(a, b, beside_);
            if (beside_.size() != 2) {
                continue;
            }
            auto first = beside_[0], second = beside_[1];
            // In `first`, a comes right before b.
            const auto runs = [&](Index t) {
                const auto& c = corners_[t];
                return (c[0] == a && c[1] == b) || (c[1] == a && c[2] == b) || (c[2] == a && c[0] == b);
            };
            if (!runs(first)) {
                std::swap(first, second);
            }
            if (!runs(first) || runs(second)) {
                continue;
            }
            const auto c = Third(first, a, b), d = Third(second, a, b);
            if (c == d) {
                continue;
            }
            Neighbors(c, near);
            if (std::binary_search(near.begin(), near.end(), d)) {
                continue;
            }
            const auto off = [&](Index p, int change) {
                const int difference = static_cast<int>(around_[p].size()) + change - wanted(p);
                return difference * difference;
            };
            const int now = off(a, 0) + off(b, 0) + off(c, 0) + off(d, 0);
            const int then = off(a, -1) + off(b, -1) + off(c, 1) + off(d, 1);
            if (then >= now) {
                continue;
            }
            const Vec3 normal = Unit(AreaVector(points_[a], points_[b], points_[c]) +
                                     AreaVector(points_[b], points_[a], points_[d]));
            const Vec3 one = AreaVector(points_[a], points_[d], points_[c]);
            const Vec3 two = AreaVector(points_[d], points_[b], points_[c]);
            if (Dot(Unit(one), normal) < 0.8 || Dot(Unit(two), normal) < 0.8) {
                continue;
            }
            corners_[first] = {a, d, c};
            corners_[second] = {d, b, c};
            Forget(b, first);
            Forget(a, second);
            around_[d].push_back(first);
            around_[c].push_back(second);
        }
    }

    void Relax() {
        std::vector<Vec3> moved = points_;
        std::vector<Index> near;
        for (std::size_t p = 0; p < points_.size(); ++p) {
            if (place_[p] != Place::Free || around_[p].empty()) {
                continue;
            }
            Vec3 normal{};
            for (const auto t : around_[p]) {
                const auto& c = corners_[t];
                normal = normal + AreaVector(points_[c[0]], points_[c[1]], points_[c[2]]);
            }
            normal = Unit(normal);
            Neighbors(static_cast<Index>(p), near);
            Vec3 middle{};
            for (const auto next : near) {
                middle = middle + points_[next];
            }
            const Vec3 step = middle * (1.0 / static_cast<double>(near.size())) - points_[p];
            moved[p] = points_[p] + step - normal * Dot(step, normal);
            if (surface_) {
                moved[p] = surface_->NearestTo(moved[p]).point;
            }
        }
        // A step that would turn a triangle over is not taken.
        for (std::size_t p = 0; p < points_.size(); ++p) {
            if (place_[p] != Place::Free || around_[p].empty()) {
                continue;
            }
            const Vec3 old = points_[p];
            const auto good = [&]() {
                return std::all_of(around_[p].begin(), around_[p].end(), [&](Index t) {
                    const auto& c = corners_[t];
                    points_[p] = old;
                    const Vec3 before = AreaVector(points_[c[0]], points_[c[1]], points_[c[2]]);
                    points_[p] = moved[p];
                    const Vec3 after = AreaVector(points_[c[0]], points_[c[1]], points_[c[2]]);
                    return Dot(before, after) > 0.25 * Length(before) * Length(after);
                });
            };
            points_[p] = good() ? moved[p] : old;
        }
    }

    RemeshOptions options_;
    std::vector<Vec3> points_;
    std::vector<std::array<Index, 3>> corners_;
    std::vector<bool> alive_;
    std::vector<std::vector<Index>> around_; // The triangles at each point
    std::vector<Place> place_;
    std::unordered_set<std::uint64_t> kept_;
    std::unique_ptr<DistanceField> surface_;
    std::vector<Index> beside_;
};

/// The neighbors of each point, one list after the other.
struct Net {
    std::vector<std::size_t> start;
    std::vector<Index> next;
};
Net NetOf(const Triangles& mesh) {
    const auto sides = SidesOf(mesh);
    std::vector<std::pair<Index, Index>> pairs;
    for (const auto& side : sides) {
        pairs.emplace_back(side.from, side.to);
        pairs.emplace_back(side.to, side.from);
    }
    std::sort(pairs.begin(), pairs.end());
    pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
    Net net;
    net.start.assign(mesh.points.size() + 1, 0);
    for (const auto& [from, to] : pairs) {
        ++net.start[from + 1];
        net.next.push_back(to);
    }
    for (std::size_t i = 1; i < net.start.size(); ++i) {
        net.start[i] += net.start[i - 1];
    }
    return net;
}

/// One round of Fair, with the weights that fit the present places.
void FairOnce(Triangles& mesh, const std::vector<bool>& fixed, const Net& net) {
    const std::size_t n = mesh.points.size();
    std::vector<double> weight(net.next.size(), 0.0); // Those of one point add up to 1
    for (std::size_t p = 0; p < n; ++p) {
        double total = 0.0;
        for (std::size_t i = net.start[p]; i < net.start[p + 1]; ++i) {
            weight[i] = 1.0 / std::max(Distance(mesh.points[p], mesh.points[net.next[i]]), 1.0e-12);
            total += weight[i];
        }
        for (std::size_t i = net.start[p]; i < net.start[p + 1]; ++i) {
            weight[i] /= total;
        }
    }
    const auto bend = [&](const std::vector<Vec3>& x) {
        std::vector<Vec3> out(n);
        for (std::size_t p = 0; p < n; ++p) {
            const std::size_t first = net.start[p], last = net.start[p + 1];
            if (first == last) {
                continue;
            }
            Vec3 sum{};
            for (std::size_t i = first; i < last; ++i) {
                sum = sum + x[net.next[i]] * weight[i];
            }
            out[p] = x[p] - sum;
        }
        return out;
    };
    const auto back = [&](const std::vector<Vec3>& y) {
        std::vector<Vec3> out = y;
        for (std::size_t p = 0; p < n; ++p) {
            const std::size_t first = net.start[p], last = net.start[p + 1];
            for (std::size_t i = first; i < last; ++i) {
                out[net.next[i]] = out[net.next[i]] - y[p] * weight[i];
            }
        }
        for (std::size_t p = 0; p < n; ++p) {
            if (fixed[p]) {
                out[p] = {};
            }
        }
        return out;
    };
    const auto product = [](const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
        double sum = 0.0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            sum += Dot(a[i], b[i]);
        }
        return sum;
    };
    std::vector<Vec3> rest = back(bend(mesh.points));
    for (auto& r : rest) {
        r = r * -1.0;
    }
    std::vector<Vec3> direction = rest;
    double size = product(rest, rest);
    const double enough = size * 1.0e-16;
    for (int step = 0; step < 2000 && size > enough && size > 0.0; ++step) {
        const auto applied = back(bend(direction));
        const double curve = product(direction, applied);
        if (!(curve > 0.0)) {
            break;
        }
        const double along = size / curve;
        for (std::size_t p = 0; p < n; ++p) {
            mesh.points[p] = mesh.points[p] + direction[p] * along;
            rest[p] = rest[p] - applied[p] * along;
        }
        const double next = product(rest, rest);
        for (std::size_t p = 0; p < n; ++p) {
            direction[p] = rest[p] + direction[p] * (next / size);
        }
        size = next;
    }
}

} // namespace

Triangles Remesh(const Triangles& mesh, const RemeshOptions& options) {
    Remesher remesher(mesh, options);
    remesher.Run();
    return remesher.Take();
}

void Fair(Triangles& mesh, const std::vector<bool>& fixed) {
    // The least sum of the squared bends, where the bend at a point is how far it lies from the middle
    // of its neighbors. Near ones count for more, because triangles of different sizes meet at the rim.
    // Found with conjugate gradients. The weights depend on the places, so this runs a few times.
    const Net net = NetOf(mesh);
    for (int round = 0; round < 4; ++round) {
        FairOnce(mesh, fixed, net);
    }
}

Result<Triangles> RemeshMesh(const Triangles& mesh, double length, bool keepEdges) {
    const auto ready = Ready(mesh);
    if (!ready) {
        return ready;
    }
    const double size = SizeOf(ready.value);
    if (!(length > 0.0) || length < size * 1.0e-5) {
        return Result<Triangles>::Failure("Enter a longer side");
    }
    double area = 0.0;
    for (const auto& c : ready.value.corners) {
        area += Length(AreaVector(ready.value.points[c[0]], ready.value.points[c[1]], ready.value.points[c[2]]));
    }
    const double expected = area / (0.433 * length * length);
    if (expected > static_cast<double>(kMaxTriangles) / 4.0) {
        return Result<Triangles>::Failure("That would make more than a million triangles. Enter a longer side");
    }
    return Result<Triangles>::Success(Remesh(ready.value, {length, 8, keepEdges, false, true}));
}

Result<Triangles> SmoothMesh(const Triangles& mesh, int passes, bool keepEdges) {
    auto ready = Ready(mesh);
    if (!ready) {
        return ready;
    }
    if (passes < 1 || passes > 200) {
        return Result<Triangles>::Failure("The strength goes from 1 to 200");
    }
    auto& points = ready.value.points;
    const Net net = NetOf(ready.value);
    // Points on a kept edge only follow their neighbors on it. Where several meet, they stay.
    std::vector<std::vector<Index>> along(points.size());
    if (keepEdges) {
        for (const auto key : SharpEdges(ready.value, true)) {
            const auto a = static_cast<Index>(key >> 32), b = static_cast<Index>(key & 0xffffffffu);
            along[a].push_back(b);
            along[b].push_back(a);
        }
    }
    const auto step = [&](double weight) {
        std::vector<Vec3> next = points;
        for (std::size_t p = 0; p < points.size(); ++p) {
            const bool onEdge = !along[p].empty();
            if (onEdge && (along[p].size() != 2 ||
                           Dot(Unit(points[along[p][0]] - points[p]), Unit(points[p] - points[along[p][1]])) < 0.8)) {
                continue;
            }
            Vec3 sum{};
            double total = 0.0;
            const auto add = [&](Index other) {
                // Near points count for more, so that uneven triangles do not drift.
                const double w = 1.0 / std::max(Distance(points[p], points[other]), 1.0e-12);
                sum = sum + points[other] * w;
                total += w;
            };
            if (onEdge) {
                add(along[p][0]);
                add(along[p][1]);
            } else {
                for (std::size_t i = net.start[p]; i < net.start[p + 1]; ++i) {
                    add(net.next[i]);
                }
            }
            if (total > 0.0) {
                next[p] = points[p] + (sum * (1.0 / total) - points[p]) * weight;
            }
        }
        points = std::move(next);
    };
    // Taubin, "A signal processing approach to fair surface design": a step back after each step keeps
    // the size.
    for (int pass = 0; pass < passes; ++pass) {
        step(0.5);
        step(-0.51);
    }
    return ready;
}

} // namespace spark3d::meshedit
