#include "roof_planes.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kNear = 1e-6; // Meters

/// A side of the outline as it moves inward while the roof rises
struct Side {
    Point2 at{};
    Point2 way{};       // One meter along it, with the roof on the left
    double speed = 0.0; // Meters inward for each meter up
    [[nodiscard]] Point2 Inward() const { return {-way.y, way.x}; }
};

/// The corner before the side that starts there
struct Corner {
    Point2 at{};
    std::size_t side = 0;
};
using Ring = std::vector<Corner>;

double Cross(const Point2& a, const Point2& b) {
    return a.x * b.y - a.y * b.x;
}

double Dot(const Point2& a, const Point2& b) {
    return a.x * b.x + a.y * b.y;
}

Point2 Minus(const Point2& a, const Point2& b) {
    return {a.x - b.x, a.y - b.y};
}

double Distance(const Point2& a, const Point2& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

/// True when the point is on the line between the two others
bool IsBetween(const Point2& p, const Point2& a, const Point2& b) {
    const double length = Distance(a, b);
    if (length < kNear) {
        return Distance(p, a) < kNear;
    }
    const Point2 way{(b.x - a.x) / length, (b.y - a.y) / length};
    const double along = Dot(Minus(p, a), way);
    return std::abs(Cross(way, Minus(p, a))) < kNear && along > -kNear && along < length + kNear;
}

double AreaOfRing(const Ring& ring) {
    Loop loop;
    for (const auto& corner : ring) {
        loop.push_back(corner.at);
    }
    return AreaOf(loop);
}

/// Lets the sides of an outline move inward together. Where they meet, they end or part.
class Rising {
public:
    Rising(const Loop& outline, const std::vector<double>& slopes) {
        Ring ring;
        for (std::size_t i = 0; i < outline.size(); ++i) {
            const Point2& a = outline[i];
            const Point2& b = outline[(i + 1) % outline.size()];
            const double length = Distance(a, b);
            const double speed = slopes[i] >= 90.0 ? 0.0 : 1.0 / std::tan(slopes[i] * std::numbers::pi / 180.0);
            sides_.push_back({a, {(b.x - a.x) / length, (b.y - a.y) / length}, speed});
            ring.push_back({a, i});
        }
        rings_.push_back(std::move(ring));
        strips_.resize(outline.size());
        Clean();
    }

    /// False when the roof does not close
    bool Run() {
        const std::size_t most = sides_.size() * 20 + 100;
        for (std::size_t step = 0; !rings_.empty(); ++step) {
            const double next = NextEvent();
            if (step > most || !std::isfinite(next)) {
                return false;
            }
            MoveOn(next);
            Clean();
        }
        return true;
    }

    struct Edge {
        Point2 from{};
        Point2 to{};
        double fromHeight = 0.0;
        double toHeight = 0.0;
    };
    /// The edges around the pieces that a side has swept
    [[nodiscard]] const std::vector<Edge>& EdgesOf(std::size_t side) const { return strips_[side]; }

private:
    /// How the corner moves for each meter up. Nothing when its two sides are parallel and move apart.
    [[nodiscard]] std::optional<Point2> WayOf(const Ring& ring, std::size_t i) const {
        const Side& before = sides_[ring[(i + ring.size() - 1) % ring.size()].side];
        const Side& after = sides_[ring[i].side];
        const double turn = Cross(before.way, after.way);
        const Point2 n = after.Inward();
        if (std::abs(turn) < 1e-9) {
            if (Dot(before.way, after.way) < 0.0 || std::abs(before.speed - after.speed) > 1e-9) {
                return std::nullopt;
            }
            return Point2{n.x * after.speed, n.y * after.speed};
        }
        // On both lines after one meter
        const Point2 m = before.Inward();
        const double d = Cross(m, n);
        return Point2{(before.speed * n.y - after.speed * m.y) / d, (after.speed * m.x - before.speed * n.x) / d};
    }

    /// The least height until a side is gone or a corner meets another side
    double NextEvent() {
        double next = std::numeric_limits<double>::infinity();
        ways_.clear();
        for (const auto& ring : rings_) {
            auto& ways = ways_.emplace_back();
            for (std::size_t i = 0; i < ring.size(); ++i) {
                const auto way = WayOf(ring, i);
                if (!way) {
                    return std::numeric_limits<double>::infinity();
                }
                ways.push_back(*way);
            }
            next = std::min({next, FirstShort(ring, ways), FirstHit(ring, ways)});
        }
        return next;
    }

    [[nodiscard]] double FirstShort(const Ring& ring, const std::vector<Point2>& ways) const {
        double first = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const std::size_t j = (i + 1) % ring.size();
            const Point2& along = sides_[ring[i].side].way;
            const double growth = Dot(Minus(ways[j], ways[i]), along);
            if (growth < -1e-12) {
                first = std::min(first, std::max(0.0, Dot(Minus(ring[j].at, ring[i].at), along) / -growth));
            }
        }
        return first;
    }

    [[nodiscard]] double FirstHit(const Ring& ring, const std::vector<Point2>& ways) const {
        double first = std::numeric_limits<double>::infinity();
        for (std::size_t k = 0; k < ring.size(); ++k) {
            for (std::size_t i = 0; i < ring.size(); ++i) {
                const std::size_t j = (i + 1) % ring.size();
                if (k == i || k == j) {
                    continue;
                }
                const Side& side = sides_[ring[i].side];
                const double away = Dot(Minus(ring[k].at, ring[i].at), side.Inward());
                const double closing = side.speed - Dot(ways[k], side.Inward());
                if (away < kNear || closing < 1e-12) {
                    continue;
                }
                const double at = away / closing;
                const auto moved = [&](std::size_t each) { return Point2{ring[each].at.x + ways[each].x * at, ring[each].at.y + ways[each].y * at}; };
                const double along = Dot(Minus(moved(k), moved(i)), side.way);
                const double length = Dot(Minus(moved(j), moved(i)), side.way);
                if (at < first && length > -kNear && along > -kNear && along < length + kNear) {
                    first = at;
                }
            }
        }
        return first;
    }

    void MoveOn(double by) {
        const double to = height_ + by;
        for (std::size_t r = 0; r < rings_.size(); ++r) {
            Ring& ring = rings_[r];
            Ring moved = ring;
            for (std::size_t i = 0; i < ring.size(); ++i) {
                moved[i].at = {ring[i].at.x + ways_[r][i].x * by, ring[i].at.y + ways_[r][i].y * by};
            }
            for (std::size_t i = 0; i < ring.size(); ++i) {
                const std::size_t j = (i + 1) % ring.size();
                auto& strip = strips_[ring[i].side];
                strip.push_back({ring[i].at, ring[j].at, height_, height_});
                strip.push_back({ring[j].at, moved[j].at, height_, to});
                strip.push_back({moved[j].at, moved[i].at, to, to});
                strip.push_back({moved[i].at, ring[i].at, to, height_});
            }
            ring = std::move(moved);
        }
        height_ = to;
    }

    /// Takes out sides without length, and splits rings that touch themselves
    void Clean() {
        std::vector<Ring> done;
        while (!rings_.empty()) {
            Ring ring = std::move(rings_.back());
            rings_.pop_back();
            for (std::size_t i = 0; i < ring.size() && ring.size() >= 3;) {
                if (Distance(ring[i].at, ring[(i + 1) % ring.size()].at) < kNear) {
                    // The side is gone. Its end is where the next one starts.
                    ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
                    i = 0;
                } else {
                    ++i;
                }
            }
            if (ring.size() < 3 || (std::abs(AreaOfRing(ring)) < kNear * 0.1 && !Split(ring))) {
                continue;
            }
            if (!Split(ring)) {
                done.push_back(std::move(ring));
            }
        }
        rings_ = std::move(done);
    }

    /// Parts the ring where a corner is on another side, and gives back whether it did
    bool Split(const Ring& ring) {
        const std::size_t n = ring.size();
        for (std::size_t k = 0; k < n; ++k) {
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t j = (i + 1) % n;
                if (k == i || k == j || !IsBetween(ring[k].at, ring[i].at, ring[j].at)) {
                    continue;
                }
                // One ring goes from the corner on along the side to its end and back to the corner.
                Ring first{{ring[k].at, ring[i].side}};
                for (std::size_t c = j; c != k; c = (c + 1) % n) {
                    first.push_back(ring[c]);
                }
                Ring second;
                for (std::size_t c = k;; c = (c + 1) % n) {
                    second.push_back(ring[c]);
                    if (c == i) {
                        break;
                    }
                }
                if (Distance(ring[k].at, ring[i].at) < kNear) {
                    second.pop_back(); // The side starts at the corner, so all of it is in the first ring.
                }
                rings_.push_back(std::move(first));
                rings_.push_back(std::move(second));
                return true;
            }
        }
        return false;
    }

    std::vector<Side> sides_;
    std::vector<Ring> rings_;
    std::vector<std::vector<Point2>> ways_;
    std::vector<std::vector<Edge>> strips_;
    double height_ = 0.0;
};

/// Puts points that are the same within a small distance into one
class Points {
public:
    std::size_t Of(const Point2& p, double height) {
        for (std::size_t i = 0; i < all_.size(); ++i) {
            if (Distance(all_[i], p) < kNear * 10.0) {
                heights_[i] = std::max(heights_[i], height);
                return i;
            }
        }
        all_.push_back(p);
        heights_.push_back(height);
        return all_.size() - 1;
    }
    [[nodiscard]] const std::vector<Point2>& All() const { return all_; }
    [[nodiscard]] double HeightOf(std::size_t i) const { return heights_[i]; }

private:
    std::vector<Point2> all_;
    std::vector<double> heights_;
};

using Line = std::pair<std::size_t, std::size_t>;

/// The lines around the pieces of one side, without those between two pieces
std::vector<Line> BorderOf(const std::vector<Line>& edges, const Points& points) {
    std::map<Line, int> count;
    for (const auto& [from, to] : edges) {
        // Through all points on the way, so that neighbors have the same lines
        std::vector<std::pair<double, std::size_t>> stops;
        const Point2& a = points.All()[from];
        const Point2& b = points.All()[to];
        for (std::size_t i = 0; i < points.All().size(); ++i) {
            const Point2& p = points.All()[i];
            if (i == from || i == to || (Distance(a, b) > kNear && IsBetween(p, a, b))) {
                stops.emplace_back(Distance(a, p), i);
            }
        }
        std::sort(stops.begin(), stops.end());
        for (std::size_t i = 0; i + 1 < stops.size(); ++i) {
            const Line back{stops[i + 1].second, stops[i].second};
            if (const auto found = count.find(back); found != count.end()) {
                if (--found->second == 0) {
                    count.erase(found);
                }
            } else {
                ++count[{back.second, back.first}];
            }
        }
    }
    std::vector<Line> out;
    for (const auto& [line, times] : count) {
        out.insert(out.end(), static_cast<std::size_t>(times), line);
    }
    return out;
}

/// Puts lines together at their ends. Nothing when they do not close.
std::optional<std::vector<std::vector<std::size_t>>> LoopsFrom(std::vector<Line> lines) {
    std::vector<std::vector<std::size_t>> out;
    while (!lines.empty()) {
        std::vector<std::size_t> loop{lines.back().first};
        std::size_t end = lines.back().second;
        lines.pop_back();
        while (end != loop.front()) {
            const auto next = std::find_if(lines.begin(), lines.end(), [&](const Line& each) { return each.first == end; });
            if (next == lines.end()) {
                return std::nullopt;
            }
            loop.push_back(end);
            end = next->second;
            lines.erase(next);
        }
        if (loop.size() >= 3) {
            out.push_back(std::move(loop));
        }
    }
    return out;
}

} // namespace

RoofPlanes RoofPlanesOf(const Loop& outline, const std::vector<double>& slopes) {
    if (outline.size() < 3 || slopes.size() != outline.size() || AreaOf(outline) <= 0.0) {
        return {{}, "The roof needs an outline and a slope for each of its sides."};
    }
    if (std::any_of(slopes.begin(), slopes.end(), [](double each) { return !(each >= 1.0 && each <= 90.0); })) {
        return {{}, "The slopes have to be between 1 and 90 degrees."};
    }
    for (std::size_t i = 0; i < outline.size(); ++i) {
        if (Distance(outline[i], outline[(i + 1) % outline.size()]) < kNear * 10.0) {
            return {{}, "Two corners of the roof are at the same place."};
        }
    }
    Rising rising(outline, slopes);
    if (!rising.Run()) {
        return {{}, "With these slopes the sides of the roof do not meet. Give more sides a slope, or neighbors in one line the same."};
    }
    Points points;
    std::vector<std::vector<Line>> edges(outline.size());
    for (std::size_t side = 0; side < outline.size(); ++side) {
        for (const auto& each : rising.EdgesOf(side)) {
            const auto from = points.Of(each.from, each.fromHeight);
            const auto to = points.Of(each.to, each.toHeight);
            if (from != to) {
                edges[side].emplace_back(from, to);
            }
        }
    }
    RoofPlanes out;
    for (std::size_t side = 0; side < outline.size(); ++side) {
        if (slopes[side] >= 90.0) {
            continue;
        }
        const auto loops = LoopsFrom(BorderOf(edges[side], points));
        if (!loops) {
            return {{}, "The sides of this roof cannot be put together."};
        }
        RoofPlane plane{side, std::tan(slopes[side] * std::numbers::pi / 180.0), {}, {}};
        for (const auto& loop : *loops) {
            Loop flat;
            std::vector<double> heights;
            for (const auto i : loop) {
                flat.push_back(points.All()[i]);
                heights.push_back(points.HeightOf(i));
            }
            if (AreaOf(flat) > kNear * 0.1) {
                plane.loops.push_back(std::move(flat));
                plane.heights.push_back(std::move(heights));
            }
        }
        if (!plane.loops.empty()) {
            out.planes.push_back(std::move(plane));
        }
    }
    return out;
}

} // namespace spark3d::bim
