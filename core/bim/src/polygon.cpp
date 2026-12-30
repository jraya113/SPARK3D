#include "polygon.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace spark3d::bim {

namespace {

using Ring = std::vector<std::uint32_t>;

/// Twice the area of the triangle. Positive when it is counterclockwise.
double Turn(const Point2& a, const Point2& b, const Point2& c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool Same(const Point2& a, const Point2& b) {
    return a.x == b.x && a.y == b.y;
}

bool Cross(const Point2& a, const Point2& b, const Point2& c, const Point2& d) {
    return Turn(a, b, c) * Turn(a, b, d) < 0.0 && Turn(c, d, a) * Turn(c, d, b) < 0.0;
}

double Distance(const Point2& a, const Point2& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

/// Cuts one corner after the other off a polygon (ear clipping).
class Cutter {
public:
    explicit Cutter(const std::vector<Loop>& loops) {
        for (const auto& loop : loops) {
            const bool outside = rings_.empty();
            Ring ring(loop.size());
            std::iota(ring.begin(), ring.end(), static_cast<std::uint32_t>(points_.size()));
            points_.insert(points_.end(), loop.begin(), loop.end());
            if ((AreaOf(loop) > 0.0) != outside) {
                std::reverse(ring.begin(), ring.end());
            }
            if (outside || ring.size() >= 3) {
                rings_.push_back(std::move(ring));
            }
        }
    }

    std::vector<std::array<std::uint32_t, 3>> Run() {
        if (rings_.empty() || rings_.front().size() < 3) {
            return {};
        }
        JoinHoles();
        Ring ring = std::move(rings_.front());
        std::vector<std::array<std::uint32_t, 3>> out;
        while (ring.size() >= 3) {
            const std::size_t at = NextCorner(ring);
            out.push_back(CornerAt(ring, at));
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(at));
        }
        return out;
    }

private:
    static std::array<std::uint32_t, 3> CornerAt(const Ring& ring, std::size_t at) {
        const std::size_t n = ring.size();
        return {ring[(at + n - 1) % n], ring[at], ring[(at + 1) % n]};
    }

    /// Connects every hole with the outside, so that one ring is left
    void JoinHoles() {
        const auto right = [this](const Ring& ring) {
            return *std::max_element(ring.begin(), ring.end(), [this](auto a, auto b) { return points_[a].x < points_[b].x; });
        };
        std::sort(rings_.begin() + 1, rings_.end(),
                  [&](const Ring& a, const Ring& b) { return points_[right(a)].x > points_[right(b)].x; });
        for (std::size_t hole = 1; hole < rings_.size(); ++hole) {
            Ring& ring = rings_.front();
            Ring& inner = rings_[hole];
            const std::uint32_t from = right(inner);
            std::rotate(inner.begin(), std::find(inner.begin(), inner.end(), from), inner.end());
            const std::size_t to = NearestSeen(from, hole);
            const std::uint32_t back = ring[to];
            Ring joint = inner;
            joint.push_back(from);
            joint.push_back(back);
            ring.insert(ring.begin() + static_cast<std::ptrdiff_t>(to) + 1, joint.begin(), joint.end());
        }
    }

    /// The place in the outer ring that is nearest to the point, with nothing between them
    std::size_t NearestSeen(std::uint32_t from, std::size_t hole) const {
        const Ring& ring = rings_.front();
        std::vector<std::size_t> order(ring.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        const Point2& start = points_[from];
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return Distance(start, points_[ring[a]]) < Distance(start, points_[ring[b]]);
        });
        for (const std::size_t at : order) {
            const Point2& end = points_[ring[at]];
            bool free = !IsCrossed(start, end, ring);
            for (std::size_t i = hole; free && i < rings_.size(); ++i) {
                free = !IsCrossed(start, end, rings_[i]);
            }
            if (free) {
                return at;
            }
        }
        return order.front();
    }

    bool IsCrossed(const Point2& a, const Point2& b, const Ring& ring) const {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            if (Cross(a, b, points_[ring[i]], points_[ring[(i + 1) % ring.size()]])) {
                return true;
            }
        }
        return false;
    }

    bool IsFree(const Ring& ring, std::size_t at) const {
        const auto corner = CornerAt(ring, at);
        const Point2& a = points_[corner[0]];
        const Point2& b = points_[corner[1]];
        const Point2& c = points_[corner[2]];
        if (Turn(a, b, c) <= 0.0) {
            return false;
        }
        return std::none_of(ring.begin(), ring.end(), [&](std::uint32_t i) {
            const Point2& p = points_[i];
            return !Same(p, a) && !Same(p, b) && !Same(p, c) && Turn(a, b, p) >= 0.0 && Turn(b, c, p) >= 0.0 &&
                   Turn(c, a, p) >= 0.0;
        });
    }

    /// A corner that can be cut off. In a polygon that crosses itself there may be none, then the flattest one.
    std::size_t NextCorner(const Ring& ring) const {
        std::size_t flattest = 0;
        double least = -1.0;
        for (std::size_t i = 0; i < ring.size(); ++i) {
            if (IsFree(ring, i)) {
                return i;
            }
            const auto corner = CornerAt(ring, i);
            const double size = std::abs(Turn(points_[corner[0]], points_[corner[1]], points_[corner[2]]));
            if (least < 0.0 || size < least) {
                least = size;
                flattest = i;
            }
        }
        return flattest;
    }

    std::vector<Point2> points_;
    std::vector<Ring> rings_;
};

} // namespace

double AreaOf(const Loop& loop) {
    double twice = 0.0;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        twice += Turn(loop.front(), loop[i], loop[(i + 1) % loop.size()]);
    }
    return twice * 0.5;
}

std::vector<std::array<std::uint32_t, 3>> TrianglesOf(const std::vector<Loop>& loops) {
    return Cutter(loops).Run();
}

} // namespace spark3d::bim
