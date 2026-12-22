#include "spark3d/kernel/mesh_shape.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <queue>
#include <utility>
#include <vector>

// Joins the two ends of one edge after another, always the edge that moves the surface least. How far
// a corner may move is measured with quadrics, as described by Garland and Heckbert in "Surface
// Simplification Using Quadric Error Metrics" (1997).

namespace spark3d::kernel {

namespace {

using Index = std::uint32_t;

Vec3 Plus(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Minus(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Times(const Vec3& a, double f) { return {a.x * f, a.y * f, a.z * f}; }
double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }

/// The sum of the squared distances from a point to a number of planes, each with a weight.
struct Quadric {
    double xx = 0.0, xy = 0.0, xz = 0.0, yy = 0.0, yz = 0.0, zz = 0.0;
    double x = 0.0, y = 0.0, z = 0.0;
    double constant = 0.0;

    void AddPlane(const Vec3& n, double d, double weight) {
        xx += weight * n.x * n.x;
        xy += weight * n.x * n.y;
        xz += weight * n.x * n.z;
        yy += weight * n.y * n.y;
        yz += weight * n.y * n.z;
        zz += weight * n.z * n.z;
        x += weight * n.x * d;
        y += weight * n.y * d;
        z += weight * n.z * d;
        constant += weight * d * d;
    }

    void Add(const Quadric& q) {
        xx += q.xx;
        xy += q.xy;
        xz += q.xz;
        yy += q.yy;
        yz += q.yz;
        zz += q.zz;
        x += q.x;
        y += q.y;
        z += q.z;
        constant += q.constant;
    }

    [[nodiscard]] double At(const Vec3& p) const {
        const double value = xx * p.x * p.x + yy * p.y * p.y + zz * p.z * p.z +
                             2.0 * (xy * p.x * p.y + xz * p.x * p.z + yz * p.y * p.z + x * p.x + y * p.y + z * p.z) +
                             constant;
        return std::max(value, 0.0);
    }

    /// The average distance from a point to the planes, where larger triangles count for more.
    [[nodiscard]] double DistanceAt(const Vec3& p) const {
        const double weight = xx + yy + zz; // The normals have length 1.
        return weight > 0.0 ? std::sqrt(At(p) / weight) : 0.0;
    }

    /// The point with the smallest sum. None where the planes do not meet in one clear point.
    [[nodiscard]] std::optional<Vec3> Lowest() const {
        const Vec3 a{xx, xy, xz};
        const Vec3 b{xy, yy, yz};
        const Vec3 c{xz, yz, zz};
        const double determinant = Dot(a, Cross(b, c));
        const double scale = (xx + yy + zz) / 3.0;
        if (!(determinant > 1.0e-4 * scale * scale * scale)) {
            return std::nullopt;
        }
        const Vec3 sum = Plus(Plus(Times(Cross(b, c), -x), Times(Cross(c, a), -y)), Times(Cross(a, b), -z));
        return Times(sum, 1.0 / determinant);
    }
};

struct Candidate {
    double cost = 0.0;
    Index a = 0;
    Index b = 0;
    Index changesOfA = 0;
    Index changesOfB = 0;

    // The order must be the same on every computer, so equal costs are told apart by the corners.
    bool operator<(const Candidate& other) const {
        if (cost != other.cost) {
            return cost > other.cost;
        }
        return a != other.a ? a > other.a : b > other.b;
    }
};

class Simplifier {
public:
    explicit Simplifier(const Triangles& mesh)
        : points_(mesh.points), corners_(mesh.corners), alive_(mesh.corners.size(), true),
          left_(mesh.corners.size()), around_(mesh.points.size()), quadrics_(mesh.points.size()),
          changes_(mesh.points.size(), 0), blocked_(mesh.points.size()),
          onRim_(mesh.points.size(), false), locked_(mesh.points.size(), false) {
        for (Index t = 0; t < corners_.size(); ++t) {
            for (const Index c : corners_[t]) {
                around_[c].push_back(t);
            }
        }
        Measure();
    }

    void ReduceTo(std::size_t triangles) {
        // An edge that could not go may be free to go after its surroundings changed.
        for (std::size_t before = left_ + 1; left_ > triangles && left_ < before;) {
            before = left_;
            QueueAll();
            while (left_ > triangles && !queue_.empty()) {
                const Candidate next = queue_.top();
                queue_.pop();
                if (next.changesOfA == changes_[next.a] && next.changesOfB == changes_[next.b]) {
                    Collapse(next.a, next.b);
                }
            }
            queue_ = {};
        }
    }

    [[nodiscard]] Triangles Take() const {
        constexpr Index kUnused = std::numeric_limits<Index>::max();
        Triangles out;
        std::vector<Index> places(points_.size(), kUnused);
        out.corners.reserve(left_);
        for (std::size_t t = 0; t < corners_.size(); ++t) {
            if (!alive_[t]) {
                continue;
            }
            auto triangle = corners_[t];
            for (Index& c : triangle) {
                if (places[c] == kUnused) {
                    places[c] = static_cast<Index>(out.points.size());
                    out.points.push_back(Plus(Times(points_[c], size_), middle_));
                }
                c = places[c];
            }
            out.corners.push_back(triangle);
        }
        return out;
    }

private:
    /// Moves the mesh to the origin at size 1, so that rounding errors stay small, and finds the planes
    /// at each corner.
    void Measure() {
        Vec3 low = points_.front();
        Vec3 high = low;
        for (const Vec3& p : points_) {
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        middle_ = Times(Plus(low, high), 0.5);
        size_ = Length(Minus(high, low));
        size_ = size_ > 0.0 ? size_ : 1.0;
        for (Vec3& p : points_) {
            p = Times(Minus(p, middle_), 1.0 / size_);
        }
        for (Index t = 0; t < corners_.size(); ++t) {
            const Vec3 across = AreaVector(corners_[t]);
            const double twiceArea = Length(across);
            if (twiceArea <= 0.0) {
                continue;
            }
            const Vec3 normal = Times(across, 1.0 / twiceArea);
            for (const Index c : corners_[t]) {
                quadrics_[c].AddPlane(normal, -Dot(normal, points_[c]), twiceArea);
            }
            for (std::size_t s = 0; s < 3; ++s) {
                KeepRim(corners_[t][s], corners_[t][(s + 1) % 3], normal);
            }
        }
    }

    /// Holds the rim of an opening in place with a plane that stands upright on it. Corners where more
    /// than two triangles share an edge do not move at all.
    void KeepRim(Index a, Index b, const Vec3& normal) {
        const auto sides = std::count_if(around_[a].begin(), around_[a].end(), [&](Index t) { return Has(t, b); });
        if (sides > 2) {
            locked_[a] = true;
            locked_[b] = true;
        }
        if (sides != 1) {
            return;
        }
        onRim_[a] = true;
        onRim_[b] = true;
        const Vec3 along = Minus(points_[b], points_[a]);
        Vec3 upright = Cross(along, normal);
        const double length = Length(upright);
        if (length > 0.0) {
            constexpr double kRimWeight = 10.0;
            upright = Times(upright, 1.0 / length);
            const double d = -Dot(upright, points_[a]);
            quadrics_[a].AddPlane(upright, d, kRimWeight * length * length);
            quadrics_[b].AddPlane(upright, d, kRimWeight * length * length);
        }
    }

    [[nodiscard]] Vec3 AreaVector(const std::array<Index, 3>& t) const {
        return Cross(Minus(points_[t[1]], points_[t[0]]), Minus(points_[t[2]], points_[t[0]]));
    }

    [[nodiscard]] bool Has(Index triangle, Index corner) const {
        const auto& t = corners_[triangle];
        return t[0] == corner || t[1] == corner || t[2] == corner;
    }

    [[nodiscard]] std::vector<Index> Neighbours(Index corner) const {
        std::vector<Index> out;
        for (const Index t : around_[corner]) {
            for (const Index c : corners_[t]) {
                if (c != corner) {
                    out.push_back(c);
                }
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    [[nodiscard]] std::pair<Vec3, double> BestPlace(Index a, Index b) const {
        Quadric sum = quadrics_[a];
        sum.Add(quadrics_[b]);
        const Vec3& p = points_[a];
        const Vec3& q = points_[b];
        const Vec3 half = Times(Plus(p, q), 0.5);
        const double length = Length(Minus(q, p));
        if (const auto lowest = sum.Lowest(); lowest && Length(Minus(*lowest, half)) <= 2.0 * length) {
            return {*lowest, sum.At(*lowest)};
        }
        std::pair<Vec3, double> best{p, sum.At(p)};
        for (const Vec3& place : {q, half}) {
            // The margin keeps a corner where it is when both places are equally good.
            if (const double cost = sum.At(place); cost < best.second * (1.0 - 1.0e-9) - 1.0e-18) {
                best = {place, cost};
            }
        }
        return best;
    }

    /// Moves that would take off a visible part of the mesh are not made.
    [[nodiscard]] bool KeepsDistance(Index a, Index b, const Vec3& place) const {
        constexpr double kFarthest = 0.03; // Of the size of the mesh
        Quadric sum = quadrics_[a];
        sum.Add(quadrics_[b]);
        return sum.DistanceAt(place) <= kFarthest;
    }

    void Queue(Index a, Index b) {
        if (locked_[a] || locked_[b]) {
            return;
        }
        if (a > b) {
            std::swap(a, b);
        }
        // On flat areas every edge costs nothing. There the short ones go first.
        const Vec3 along = Minus(points_[b], points_[a]);
        const double tie = 1.0e-9 * Dot(along, along);
        queue_.push({BestPlace(a, b).second + tie, a, b, changes_[a], changes_[b]});
    }

    void QueueAll() {
        for (Index c = 0; c < points_.size(); ++c) {
            for (const Index other : Neighbours(c)) {
                if (c < other) {
                    Queue(c, other);
                }
            }
        }
    }

    /// Joining the ends must leave a surface: no two sheets that touch along an edge, and no triangle
    /// that lies on another one.
    [[nodiscard]] bool KeepsSurface(Index a, Index b) const {
        std::vector<Index> shared;
        for (const Index t : around_[a]) {
            if (Has(t, b)) {
                shared.push_back(t);
            }
        }
        if (shared.empty() || shared.size() > 2 || (shared.size() == 2 && onRim_[a] && onRim_[b])) {
            return false;
        }
        const auto ofA = Neighbours(a);
        const auto ofB = Neighbours(b);
        std::vector<Index> common;
        std::set_intersection(ofA.begin(), ofA.end(), ofB.begin(), ofB.end(), std::back_inserter(common));
        if (common.size() != shared.size()) {
            return false;
        }
        return common.size() < 2 || std::none_of(around_[a].begin(), around_[a].end(), [&](Index t) {
                   return Has(t, common[0]) && Has(t, common[1]);
               });
    }

    /// Moving `corner` to `place` must not turn a triangle around or squeeze it to a line.
    [[nodiscard]] bool KeepsShape(Index corner, Index joined, const Vec3& place) const {
        const auto roundness = [](const Vec3& p, const Vec3& q, const Vec3& r, double twiceArea) {
            const Vec3 u = Minus(q, p);
            const Vec3 v = Minus(r, q);
            const Vec3 w = Minus(p, r);
            const double sides = Dot(u, u) + Dot(v, v) + Dot(w, w);
            return sides > 0.0 ? 2.0 * std::sqrt(3.0) * twiceArea / sides : 0.0; // 1 for equal sides
        };
        return std::all_of(around_[corner].begin(), around_[corner].end(), [&](Index t) {
            if (Has(t, joined)) {
                return true;
            }
            const auto& [i, j, k] = corners_[t];
            const Vec3& p = i == corner ? place : points_[i];
            const Vec3& q = j == corner ? place : points_[j];
            const Vec3& r = k == corner ? place : points_[k];
            const Vec3 before = AreaVector(corners_[t]);
            const Vec3 after = Cross(Minus(q, p), Minus(r, p));
            const double areaBefore = Length(before);
            const double areaAfter = Length(after);
            constexpr double kSmallestCosine = 0.2;
            constexpr double kThinnest = 0.05;
            const double old = roundness(points_[i], points_[j], points_[k], areaBefore);
            return areaAfter > 0.0 && Dot(before, after) >= kSmallestCosine * areaBefore * areaAfter &&
                   roundness(p, q, r, areaAfter) >= std::min(kThinnest, 0.5 * old);
        });
    }

    void Collapse(Index a, Index b) {
        const Vec3 place = BestPlace(a, b).first;
        if (!KeepsDistance(a, b, place) || !KeepsSurface(a, b) || !KeepsShape(a, b, place) || !KeepsShape(b, a, place)) {
            // Later moves next to this edge can make room for it.
            if (std::find(blocked_[a].begin(), blocked_[a].end(), b) == blocked_[a].end()) {
                blocked_[a].push_back(b);
            }
            return;
        }
        for (const Index t : around_[b]) {
            if (Has(t, a)) {
                alive_[t] = false;
                --left_;
                for (const Index c : corners_[t]) {
                    if (c != b) {
                        std::erase(around_[c], t);
                    }
                }
            } else {
                std::replace(corners_[t].begin(), corners_[t].end(), b, a);
                around_[a].push_back(t);
            }
        }
        around_[b].clear();
        points_[a] = place;
        quadrics_[a].Add(quadrics_[b]);
        onRim_[a] = onRim_[a] || onRim_[b];
        ++changes_[a];
        ++changes_[b];
        blocked_[a].clear();
        blocked_[b].clear();
        for (const Index other : Neighbours(a)) {
            Queue(a, other);
            for (const Index end : std::exchange(blocked_[other], {})) {
                if (end != a && !around_[end].empty()) {
                    Queue(other, end);
                }
            }
        }
    }

    std::vector<Vec3> points_;
    std::vector<std::array<Index, 3>> corners_;
    std::vector<bool> alive_;
    std::size_t left_ = 0;
    std::vector<std::vector<Index>> around_; // The triangles at each corner
    std::vector<Quadric> quadrics_;
    std::vector<Index> changes_; // Counts the moves of each corner, to find outdated candidates
    std::vector<std::vector<Index>> blocked_; // The other, higher ends of edges that could not go yet
    std::vector<bool> onRim_;
    std::vector<bool> locked_;
    std::priority_queue<Candidate> queue_;
    Vec3 middle_;
    double size_ = 1.0;
};

} // namespace

Triangles SimplifyMesh(const Triangles& mesh, std::size_t triangles) {
    Triangles joined = JoinCorners(mesh);
    if (joined.corners.size() <= triangles || joined.points.empty()) {
        return joined;
    }
    Simplifier simplifier(joined);
    simplifier.ReduceTo(triangles);
    return simplifier.Take();
}

std::size_t EstimateFaces(const Triangles& mesh) {
    const Triangles joined = JoinCorners(mesh);
    const auto count = static_cast<Index>(joined.corners.size());
    std::vector<Vec3> normals;
    std::vector<std::pair<std::pair<Index, Index>, Index>> sides; // The corners of a side and its triangle
    normals.reserve(count);
    sides.reserve(3 * joined.corners.size());
    for (Index t = 0; t < count; ++t) {
        const auto& [a, b, c] = joined.corners[t];
        const Vec3 across = Cross(Minus(joined.points[b], joined.points[a]), Minus(joined.points[c], joined.points[a]));
        const double length = Length(across);
        normals.push_back(length > 0.0 ? Times(across, 1.0 / length) : Vec3{});
        sides.push_back({std::minmax({a, b}), t});
        sides.push_back({std::minmax({b, c}), t});
        sides.push_back({std::minmax({c, a}), t});
    }
    std::sort(sides.begin(), sides.end());

    // Neighbours that face the same way are one face.
    std::vector<Index> group(count);
    std::iota(group.begin(), group.end(), Index{0});
    const auto rootOf = [&group](Index t) {
        while (group[t] != t) {
            group[t] = group[group[t]];
            t = group[t];
        }
        return t;
    };
    std::size_t faces = count;
    for (std::size_t i = 1; i < sides.size(); ++i) {
        const auto& [ends, t] = sides[i];
        const auto& [endsBefore, before] = sides[i - 1];
        constexpr double kSameDirection = 0.999998;
        if (ends == endsBefore && Dot(normals[t], normals[before]) >= kSameDirection) {
            const Index first = rootOf(t);
            const Index second = rootOf(before);
            if (first != second) {
                group[first] = second;
                --faces;
            }
        }
    }
    return faces;
}

} // namespace spark3d::kernel
