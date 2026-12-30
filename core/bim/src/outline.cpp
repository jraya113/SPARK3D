#include "outline.hpp"

#include <cmath>
#include <map>
#include <tuple>
#include <utility>

namespace spark3d::bim {

namespace {

double Along(const Vec3& p, int axis) {
    return axis == 0 ? p.x : axis == 1 ? p.y : p.z;
}

Point2 Flat(const Vec3& p, int axis) {
    return axis == 0 ? Point2{p.y, p.z} : axis == 1 ? Point2{p.x, p.z} : Point2{p.x, p.y};
}

/// Joins directed lines to loops. Points that are less than a hundredth of a millimeter apart are the same.
class LineJoiner {
public:
    void Add(const Point2& from, const Point2& to) {
        const Key a = KeyOf(from);
        const Key b = KeyOf(to);
        if (a == b) {
            return;
        }
        points_.try_emplace(a, from);
        points_.try_emplace(b, to);
        // The same line in both directions lies between two faces and is not part of the outline.
        if (const auto back = lines_.find({b, a}); back != lines_.end()) {
            if (--back->second == 0) {
                lines_.erase(back);
            }
            return;
        }
        ++lines_[{a, b}];
    }

    std::vector<Loop> Join() {
        std::vector<Loop> loops;
        while (!lines_.empty()) {
            const Key start = lines_.begin()->first.first;
            std::vector<Key> keys;
            for (Key at = start; keys.empty() || at != start;) {
                const auto next = lines_.lower_bound({at, Key{-kFar, -kFar}});
                if (next == lines_.end() || next->first.first != at) {
                    break; // The shape has a gap here
                }
                keys.push_back(at);
                at = next->first.second;
                if (--next->second == 0) {
                    lines_.erase(next);
                }
            }
            if (Loop loop = WithoutStraightCorners(keys); loop.size() >= 3) {
                loops.push_back(std::move(loop));
            }
        }
        return loops;
    }

private:
    using Key = std::pair<long long, long long>;
    static constexpr long long kFar = 4'000'000'000'000'000'000LL;

    static Key KeyOf(const Point2& p) {
        constexpr double kSteps = 1e5;
        return {std::llround(p.x * kSteps), std::llround(p.y * kSteps)};
    }

    Loop WithoutStraightCorners(const std::vector<Key>& keys) const {
        Loop out;
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const Point2& a = points_.at(keys[(i + keys.size() - 1) % keys.size()]);
            const Point2& b = points_.at(keys[i]);
            const Point2& c = points_.at(keys[(i + 1) % keys.size()]);
            const double turn = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
            const double size = std::hypot(b.x - a.x, b.y - a.y) * std::hypot(c.x - b.x, c.y - b.y);
            const bool goesOn = (b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y) > 0.0;
            if (std::abs(turn) > 1e-6 * size || !goesOn) {
                out.push_back(b);
            }
        }
        return out;
    }

    std::map<Key, Point2> points_;
    std::map<std::pair<Key, Key>, int> lines_;
};

/// The point of the edge on the plane. It is the same for both directions of the edge.
Point2 PointOnPlane(const Vec3& a, const Vec3& b, int axis, double at) {
    const bool turned = std::tie(b.x, b.y, b.z) < std::tie(a.x, a.y, a.z);
    const Vec3& from = turned ? b : a;
    const Vec3& to = turned ? a : b;
    const double t = (at - Along(from, axis)) / (Along(to, axis) - Along(from, axis));
    return Flat({from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t, from.z + (to.z - from.z) * t}, axis);
}

} // namespace

std::vector<Loop> SectionOf(const ElementMesh& mesh, int axis, double at) {
    LineJoiner lines;
    for (const auto& triangle : mesh.triangles) {
        Point2 up;
        Point2 down;
        int crossings = 0;
        for (std::size_t i = 0; i < 3; ++i) {
            const Vec3& a = mesh.points[triangle[i]];
            const Vec3& b = mesh.points[triangle[(i + 1) % 3]];
            const bool aAbove = Along(a, axis) >= at;
            const bool bAbove = Along(b, axis) >= at;
            if (aAbove != bAbove) {
                (bAbove ? up : down) = PointOnPlane(a, b, axis, at);
                ++crossings;
            }
        }
        if (crossings == 2) {
            lines.Add(down, up);
        }
    }
    auto loops = lines.Join();
    if (axis == 1) {
        for (auto& loop : loops) {
            loop = Loop(loop.rbegin(), loop.rend());
        }
    }
    return loops;
}

std::vector<Loop> SeenFrom(const ElementMesh& mesh, int axis, bool fromAbove) {
    LineJoiner lines;
    for (const auto& triangle : mesh.triangles) {
        const Loop flat{Flat(mesh.points[triangle[0]], axis), Flat(mesh.points[triangle[1]], axis), Flat(mesh.points[triangle[2]], axis)};
        const double area = AreaOf(flat);
        // Along y, flat points are mirrored.
        if (std::abs(area) < 1e-10 || (area > 0.0) != (fromAbove != (axis == 1))) {
            continue;
        }
        for (std::size_t i = 0; i < 3; ++i) {
            const Point2& a = flat[i];
            const Point2& b = flat[(i + 1) % 3];
            area > 0.0 ? lines.Add(a, b) : lines.Add(b, a);
        }
    }
    return lines.Join();
}

double AreaOf(const std::vector<Loop>& loops) {
    double sum = 0.0;
    for (const auto& loop : loops) {
        sum += AreaOf(loop);
    }
    return sum;
}

} // namespace spark3d::bim
