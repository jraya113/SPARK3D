// Outlines for freeform surfaces: the borders of a region, moved outwards and smoothed.
#include "outline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <numbers>
#include <utility>

namespace spark3d::scan {

using kernel::FreeBorder;
using kernel::Vec2;

namespace {

struct Mark {
    Vec2 at;
    int joins = -1;
};
using Line = std::vector<Mark>; // Closed

double AreaOf(const Line& line) {
    double sum = 0.0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const Vec2 &a = line[i].at, &b = line[(i + 1) % line.size()].at;
        sum += 0.5 * (a.u * b.v - b.u * a.v);
    }
    return sum;
}

/// Values at the corners of a grid, above zero outside.
class Field {
public:
    Field(const std::vector<std::vector<Vec2>>& loops, const std::vector<BorderSpot>& spots, double extend, double joinReach) : spots_(spots) {
        double highX = -1.0e300, highY = -1.0e300;
        lowX_ = lowY_ = 1.0e300;
        for (const auto& spot : spots) {
            lowX_ = std::min(lowX_, spot.x);
            lowY_ = std::min(lowY_, spot.y);
            highX = std::max(highX, spot.x);
            highY = std::max(highY, spot.y);
        }
        const double margin = 1.05 * std::max(extend, joinReach);
        const double size = std::max(highX - lowX_, highY - lowY_) + 2.0 * margin;
        constexpr double kUsual = 240.0, kMost = 600.0;
        cell_ = std::max(size / kMost, std::min(size / kUsual, 0.5 * std::max(joinReach, 1.0e-9)));
        lowX_ -= margin + 3.0 * cell_;
        lowY_ -= margin + 3.0 * cell_;
        nx_ = static_cast<int>((highX - lowX_ + margin) / cell_) + 5;
        ny_ = static_cast<int>((highY - lowY_ + margin) / cell_) + 5;
        FindNearest();
        const auto inside = FindInside(loops);
        values_.resize(nearest_.size());
        for (int j = 0; j < ny_; ++j) {
            for (int i = 0; i < nx_; ++i) {
                const auto k = At(i, j);
                const auto& spot = spots_[static_cast<std::size_t>(nearest_[k])];
                const double away = DistanceTo(i, j, nearest_[k]);
                values_[k] = (inside[k] != 0 ? -away : away) - (spot.joins < 0 ? extend : joinReach);
            }
        }
    }

    [[nodiscard]] double Cell() const { return cell_; }

    /// The closed lines where the value is zero, with the inside on the left.
    [[nodiscard]] std::vector<Line> Lines() const {
        // Each square has up to two pieces of a line. They go from one side of the square to another.
        std::map<std::size_t, std::size_t> next;
        const auto sideOf = [this](int i, int j, int side) { // Below, right, above, left
            switch (side) {
            case 0: return 2 * At(i, j);
            case 1: return 2 * At(i + 1, j) + 1;
            case 2: return 2 * At(i, j + 1);
            default: return 2 * At(i, j) + 1;
            }
        };
        for (int j = 0; j + 1 < ny_; ++j) {
            for (int i = 0; i + 1 < nx_; ++i) {
                const std::array<bool, 4> in{values_[At(i, j)] < 0.0, values_[At(i + 1, j)] < 0.0, values_[At(i + 1, j + 1)] < 0.0, values_[At(i, j + 1)] < 0.0};
                for (int side = 0; side < 4; ++side) {
                    // A piece starts where the corners change from inside to outside, going around to the left.
                    if (!in[static_cast<std::size_t>(side)] || in[static_cast<std::size_t>((side + 1) % 4)]) {
                        continue;
                    }
                    int end = side;
                    do {
                        end = (end + 3) % 4;
                    } while (in[static_cast<std::size_t>(end)] || !in[static_cast<std::size_t>((end + 1) % 4)]);
                    next[sideOf(i, j, side)] = sideOf(i, j, end);
                }
            }
        }
        std::vector<Line> lines;
        while (!next.empty()) {
            Line line;
            for (auto it = next.begin(); it != next.end();) {
                const std::size_t to = it->second;
                line.push_back(MarkOn(it->first));
                next.erase(it);
                it = next.find(to);
            }
            lines.push_back(std::move(line));
        }
        return lines;
    }

private:
    [[nodiscard]] std::size_t At(int i, int j) const { return static_cast<std::size_t>(j) * static_cast<std::size_t>(nx_) + static_cast<std::size_t>(i); }
    [[nodiscard]] double X(int i) const { return lowX_ + cell_ * i; }
    [[nodiscard]] double Y(int j) const { return lowY_ + cell_ * j; }
    [[nodiscard]] double DistanceTo(int i, int j, int spot) const {
        const auto& s = spots_[static_cast<std::size_t>(spot)];
        return std::hypot(X(i) - s.x, Y(j) - s.y);
    }

    /// Hands the nearest spot on from corner to corner, forth and back.
    void FindNearest() {
        nearest_.assign(static_cast<std::size_t>(nx_) * static_cast<std::size_t>(ny_), -1);
        const auto offer = [this](int i, int j, int spot) {
            if (i < 0 || j < 0 || i >= nx_ || j >= ny_ || spot < 0) {
                return;
            }
            auto& now = nearest_[At(i, j)];
            if (now < 0 || DistanceTo(i, j, spot) < DistanceTo(i, j, now)) {
                now = spot;
            }
        };
        for (std::size_t s = 0; s < spots_.size(); ++s) {
            const int i = static_cast<int>((spots_[s].x - lowX_) / cell_), j = static_cast<int>((spots_[s].y - lowY_) / cell_);
            for (const int di : {0, 1}) {
                for (const int dj : {0, 1}) {
                    offer(i + di, j + dj, static_cast<int>(s));
                }
            }
        }
        for (int pass = 0; pass < 2; ++pass) {
            for (const int way : {1, -1}) {
                for (int b = 0; b < ny_; ++b) {
                    const int j = way > 0 ? b : ny_ - 1 - b;
                    for (const int along : {1, -1}) {
                        for (int a = 0; a < nx_; ++a) {
                            const int i = along > 0 ? a : nx_ - 1 - a;
                            for (const auto& [di, dj] : {std::pair{-along, 0}, std::pair{-1, -way}, std::pair{0, -way}, std::pair{1, -way}}) {
                                if (i + di >= 0 && i + di < nx_ && j + dj >= 0 && j + dj < ny_) {
                                    offer(i, j, nearest_[At(i + di, j + dj)]);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    /// Whether a line to the left crosses the loops an odd number of times.
    [[nodiscard]] std::vector<char> FindInside(const std::vector<std::vector<Vec2>>& loops) const {
        std::vector<char> inside(nearest_.size(), 0);
        for (int j = 0; j < ny_; ++j) {
            std::vector<double> crossings;
            const double y = Y(j);
            for (const auto& loop : loops) {
                for (std::size_t k = 0; k < loop.size(); ++k) {
                    const Vec2 &a = loop[k], &b = loop[(k + 1) % loop.size()];
                    if ((a.v <= y) != (b.v <= y)) {
                        crossings.push_back(a.u + (b.u - a.u) * (y - a.v) / (b.v - a.v));
                    }
                }
            }
            std::sort(crossings.begin(), crossings.end());
            std::size_t passed = 0;
            for (int i = 0; i < nx_; ++i) {
                while (passed < crossings.size() && crossings[passed] <= X(i)) {
                    ++passed;
                }
                inside[At(i, j)] = static_cast<char>(passed % 2);
            }
        }
        return inside;
    }

    [[nodiscard]] Mark MarkOn(std::size_t side) const {
        const std::size_t a = side / 2, b = side % 2 == 0 ? a + 1 : a + static_cast<std::size_t>(nx_);
        const double part = values_[a] / (values_[a] - values_[b]);
        const int i = static_cast<int>(a % static_cast<std::size_t>(nx_)), j = static_cast<int>(a / static_cast<std::size_t>(nx_));
        const int spot = nearest_[part < 0.5 ? a : b];
        return {{X(i) + (side % 2 == 0 ? part * cell_ : 0.0), Y(j) + (side % 2 == 1 ? part * cell_ : 0.0)}, spots_[static_cast<std::size_t>(spot)].joins};
    }

    const std::vector<BorderSpot>& spots_;
    double lowX_ = 0.0, lowY_ = 0.0, cell_ = 1.0;
    int nx_ = 0, ny_ = 0;
    std::vector<int> nearest_;
    std::vector<double> values_;
};

/// Evens out the steps of the grid. The ends stay.
void Smooth(std::vector<Vec2>& points, bool isClosed, int passes) {
    const std::size_t n = points.size();
    for (int pass = 0; pass < passes && n > 4; ++pass) {
        const auto before = points;
        for (std::size_t i = isClosed ? 0 : 1; i < (isClosed ? n : n - 1); ++i) {
            const Vec2 &a = before[(i + n - 1) % n], &b = before[i], &c = before[(i + 1) % n];
            points[i] = {0.25 * (a.u + 2.0 * b.u + c.u), 0.25 * (a.v + 2.0 * b.v + c.v)};
        }
    }
}

/// Cuts a closed line where it changes its neighbor or turns sharply.
std::vector<FreeBorder> PartsOf(Line line, double cell, double joinReach) {
    const std::size_t n = line.size();
    // Very short changes are only errors of the grid.
    const std::size_t shortest = std::max<std::size_t>(4, n / 60);
    for (std::size_t round = 0; round < n; ++round) {
        std::size_t start = 0;
        while (start < n && line[start].joins == line[(start + n - 1) % n].joins) {
            ++start;
        }
        if (start == n) {
            break;
        }
        bool isChanged = false;
        for (std::size_t k = 0; k < n;) {
            std::size_t length = 1;
            while (k + length < n && line[(start + k + length) % n].joins == line[(start + k) % n].joins) {
                ++length;
            }
            if (length < shortest) {
                const int other = line[(start + k + n - 1) % n].joins;
                for (std::size_t i = 0; i < length; ++i) {
                    line[(start + k + i) % n].joins = other;
                }
                isChanged = true;
                break;
            }
            k += length;
        }
        if (!isChanged) {
            break;
        }
    }
    constexpr std::size_t kLook = 4;
    std::vector<double> turns(n, 0.0);
    for (std::size_t i = 0; n > 4 * kLook && i < n; ++i) {
        const Vec2 &a = line[(i + n - kLook) % n].at, &b = line[i].at, &c = line[(i + kLook) % n].at;
        const double ux = b.u - a.u, uy = b.v - a.v, wx = c.u - b.u, wy = c.v - b.v;
        turns[i] = std::abs(std::atan2(ux * wy - uy * wx, ux * wx + uy * wy));
    }
    std::vector<std::size_t> cuts;
    for (std::size_t i = 0; i < n; ++i) {
        bool isCorner = turns[i] > 40.0 * std::numbers::pi / 180.0;
        for (std::size_t k = 1; k <= kLook && isCorner; ++k) {
            isCorner = turns[i] >= turns[(i + k) % n] && turns[i] > turns[(i + n - k) % n];
        }
        if (isCorner || line[i].joins != line[(i + n - 1) % n].joins) {
            cuts.push_back(i);
        }
    }
    // Where the surface runs into another one, both lie on each other for a while, so the line may be placed freely there.
    constexpr int kEven = 6;
    const auto passesFor = [&](const FreeBorder& part) {
        const double cells = 0.5 * joinReach / cell; // It moves by less than that.
        return part.joins < 0 ? kEven : std::clamp(static_cast<int>(cells * cells), kEven, 150);
    };
    std::vector<FreeBorder> parts;
    if (cuts.empty()) {
        FreeBorder all{{}, line.front().joins};
        for (const auto& mark : line) {
            all.points.push_back(mark.at);
        }
        Smooth(all.points, true, passesFor(all));
        all.points.push_back(all.points.front());
        parts.push_back(std::move(all));
    }
    for (std::size_t c = 0; c < cuts.size(); ++c) {
        const std::size_t from = cuts[c], count = c + 1 < cuts.size() ? cuts[c + 1] - from : cuts.front() + n - from;
        FreeBorder part{{}, line[from].joins};
        for (std::size_t k = 0; k <= count; ++k) {
            part.points.push_back(line[(from + k) % n].at);
        }
        Smooth(part.points, false, passesFor(part));
        parts.push_back(std::move(part));
    }
    // Points every few cells are enough for a smooth line.
    for (auto& part : parts) {
        std::vector<Vec2> fewer{part.points.front()};
        for (std::size_t i = 1; i + 1 < part.points.size(); ++i) {
            const auto away = [&](const Vec2& p) { return std::hypot(part.points[i].u - p.u, part.points[i].v - p.v); };
            if (away(fewer.back()) >= 3.0 * cell && away(part.points.back()) >= 1.5 * cell) {
                fewer.push_back(part.points[i]);
            }
        }
        fewer.push_back(part.points.back());
        part.points = std::move(fewer);
    }
    return parts;
}

} // namespace

std::vector<std::vector<FreeBorder>> OutlinesAround(const std::vector<std::vector<Vec2>>& loops, const std::vector<BorderSpot>& spots,
                                                    double extend, double joinReach) {
    std::vector<std::vector<FreeBorder>> out;
    if (spots.empty()) {
        return out;
    }
    const Field field(loops, spots, extend, joinReach);
    auto lines = field.Lines();
    std::erase_if(lines, [&field](const Line& line) { return std::abs(AreaOf(line)) < 30.0 * field.Cell() * field.Cell(); });
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return std::abs(AreaOf(a)) > std::abs(AreaOf(b)); });
    for (std::size_t i = 0; i < lines.size(); ++i) {
        // One outer line, and openings, which go the other way. Islands beside it would make a second face.
        if (i == 0 || AreaOf(lines[i]) * AreaOf(lines.front()) < 0.0) {
            out.push_back(PartsOf(lines[i], field.Cell(), joinReach));
        }
    }
    return out;
}

} // namespace spark3d::scan
