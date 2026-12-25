// Lays a smooth surface over a freeform part of a scan.
#include "spark3d/scan/freeform.hpp"
#include "outline.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::scan {

using kernel::HeightSurface;
using kernel::Vec2;

namespace {

constexpr double kSmoothCosine = 0.94; // 20 degrees between two surfaces are still no edge.
constexpr int kMostPieces = 72;        // Of the surface, in one direction

struct Height { // A place that the surface should go through
    double x = 0.0, y = 0.0, z = 0.0;
    double weight = 0.0;
};

/// The four cubic pieces that are not zero at `t`, from 0 to 1 within a step, and their derivatives.
std::array<double, 4> Pieces(double t, int derivative) {
    const double s = 1.0 - t;
    switch (derivative) {
    case 0: return {s * s * s / 6.0, (3.0 * t * t * t - 6.0 * t * t + 4.0) / 6.0, (-3.0 * t * t * t + 3.0 * t * t + 3.0 * t + 1.0) / 6.0, t * t * t / 6.0};
    case 1: return {-0.5 * s * s, 0.5 * (3.0 * t * t - 4.0 * t), 0.5 * (-3.0 * t * t + 2.0 * t + 1.0), 0.5 * t * t};
    default: return {s, 3.0 * t - 2.0, 1.0 - 3.0 * t, t};
    }
}

/// Finds the heights by least squares. Neighbors in the system are near each other, so it is a band.
class Solver {
public:
    explicit Solver(const HeightSurface& surface) : surface_(surface), nx_(surface.piecesX + 3), ny_(surface.piecesY + 3) {
        const auto n = static_cast<std::size_t>(nx_ * ny_);
        band_ = static_cast<std::size_t>(3 * ny_ + 4);
        matrix_.assign(n * band_, 0.0);
        right_.assign(n, 0.0);
    }

    void Add(const Height& h) { AddRow(h.x, h.y, 0, 0, h.weight, h.z); }

    /// Bends cost as much as a distance of `weight` times their strength.
    void AddBending(double weight) {
        constexpr std::array<double, 3> kAt{0.1127016653792583, 0.5, 0.8872983346207417}, kShare{5.0 / 18.0, 8.0 / 18.0, 5.0 / 18.0};
        const double each = weight / (surface_.piecesX * surface_.piecesY);
        for (int i = 0; i < surface_.piecesX; ++i) {
            for (int j = 0; j < surface_.piecesY; ++j) {
                for (std::size_t a = 0; a < 3; ++a) {
                    for (std::size_t b = 0; b < 3; ++b) {
                        const double x = surface_.fromX + (i + kAt[a]) * surface_.stepX, y = surface_.fromY + (j + kAt[b]) * surface_.stepY;
                        const double w = each * kShare[a] * kShare[b];
                        AddRow(x, y, 2, 0, w, 0.0);
                        AddRow(x, y, 0, 2, w, 0.0);
                        AddRow(x, y, 1, 1, 2.0 * w, 0.0);
                    }
                }
            }
        }
    }

    [[nodiscard]] bool Solve(std::vector<double>& heights) {
        const std::size_t n = right_.size();
        double largest = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            largest = std::max(largest, At(i, 0));
        }
        for (std::size_t i = 0; i < n; ++i) {
            At(i, 0) += 1.0e-13 * largest;
        }
        // Cholesky, where row i holds what lies left of the diagonal
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t first = i >= band_ ? i - band_ + 1 : 0;
            for (std::size_t j = first; j <= i; ++j) {
                double sum = At(i, i - j);
                const std::size_t start = std::max(first, j >= band_ ? j - band_ + 1 : 0);
                const double* a = &matrix_[i * band_ + (i - start)];
                const double* b = &matrix_[j * band_ + (j - start)];
                for (std::size_t k = start; k < j; ++k) {
                    sum -= *a-- * *b--;
                }
                if (i == j) {
                    if (!(sum > 0.0)) {
                        return false;
                    }
                    At(i, 0) = std::sqrt(sum);
                } else {
                    At(i, i - j) = sum / At(j, 0);
                }
            }
        }
        heights = right_;
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = i >= band_ ? i - band_ + 1 : 0; j < i; ++j) {
                heights[i] -= At(i, i - j) * heights[j];
            }
            heights[i] /= At(i, 0);
        }
        for (std::size_t i = n; i-- > 0;) {
            heights[i] /= At(i, 0);
            for (std::size_t j = i >= band_ ? i - band_ + 1 : 0; j < i; ++j) {
                heights[j] -= At(i, i - j) * heights[i];
            }
        }
        return std::all_of(heights.begin(), heights.end(), [](double h) { return std::isfinite(h); });
    }

private:
    [[nodiscard]] double& At(std::size_t row, std::size_t left) { return matrix_[row * band_ + left]; }

    void AddRow(double x, double y, int alongX, int alongY, double weight, double value) {
        const double u = (x - surface_.fromX) / surface_.stepX, v = (y - surface_.fromY) / surface_.stepY;
        const int i = std::clamp(static_cast<int>(std::floor(u)), 0, surface_.piecesX - 1);
        const int j = std::clamp(static_cast<int>(std::floor(v)), 0, surface_.piecesY - 1);
        const auto px = Pieces(u - i, alongX), py = Pieces(v - j, alongY);
        const double scale = std::pow(surface_.stepX, -alongX) * std::pow(surface_.stepY, -alongY);
        std::array<std::size_t, 16> places{};
        std::array<double, 16> values{};
        for (std::size_t a = 0; a < 4; ++a) {
            for (std::size_t b = 0; b < 4; ++b) {
                places[4 * a + b] = static_cast<std::size_t>((i + static_cast<int>(a)) * ny_ + j + static_cast<int>(b));
                values[4 * a + b] = scale * px[a] * py[b];
            }
        }
        for (std::size_t a = 0; a < 16; ++a) {
            right_[places[a]] += weight * values[a] * value;
            for (std::size_t b = 0; b <= a; ++b) {
                At(places[a], places[a] - places[b]) += weight * values[a] * values[b];
            }
        }
    }

    const HeightSurface& surface_;
    int nx_, ny_;
    std::size_t band_ = 0;
    std::vector<double> matrix_, right_;
};

/// The value that `share` of the values stay below.
double Ranked(std::vector<double> values, double share) {
    if (values.empty()) {
        return 0.0;
    }
    const auto at = values.begin() + static_cast<std::ptrdiff_t>(share * static_cast<double>(values.size() - 1));
    std::nth_element(values.begin(), at, values.end());
    return *at;
}

/// One closed border of the region.
struct Loop {
    std::vector<std::uint32_t> points;
    std::vector<int> joins; // By point
    double area = 0.0;      // Seen from above
};

/// Turns the plane so that the points fill a rectangle along X and Y best.
Vec3 BestX(const Vec3& way, const std::vector<Vec3>& points) {
    const Vec3 start = SquareTo(way), across = Cross(way, start);
    std::vector<Vec2> flat;
    for (std::size_t i = 0; i < points.size(); i += points.size() / 3000 + 1) {
        flat.push_back({Dot(points[i], start), Dot(points[i], across)});
    }
    double least = std::numeric_limits<double>::max(), best = 0.0;
    for (int degrees = 0; degrees < 90; degrees += 2) {
        const double angle = degrees * 3.14159265358979 / 180.0, c = std::cos(angle), s = std::sin(angle);
        double lowU = 1.0e300, highU = -1.0e300, lowV = 1.0e300, highV = -1.0e300;
        for (const auto& p : flat) {
            const double u = c * p.u + s * p.v, v = c * p.v - s * p.u;
            lowU = std::min(lowU, u);
            highU = std::max(highU, u);
            lowV = std::min(lowV, v);
            highV = std::max(highV, v);
        }
        if (const double area = (highU - lowU) * (highV - lowV); area < 0.999 * least) {
            least = area;
            best = angle;
        }
    }
    return Unit(Add(Times(start, std::cos(best)), across, std::sin(best)));
}

bool IsWithin(const std::vector<std::vector<Vec2>>& loops, double x, double y) {
    bool isInside = false;
    for (const auto& loop : loops) {
        for (std::size_t i = 0, k = loop.size() - 1; i < loop.size(); k = i++) {
            const Vec2 &a = loop[i], &b = loop[k];
            if ((a.v <= y) != (b.v <= y) && x > a.u + (b.u - a.u) * (y - a.v) / (b.v - a.v)) {
                isInside = !isInside;
            }
        }
    }
    return isInside;
}

/// Short changes along a border are errors of the scan, so they become like what is around them.
void Settle(std::vector<int>& joins) {
    const std::size_t n = joins.size();
    const std::size_t reach = std::clamp<std::size_t>(n / 40, 1, 12);
    if (n < 2 * reach + 1) {
        return;
    }
    const auto before = joins;
    for (std::size_t i = 0; i < n; ++i) {
        std::map<int, std::size_t> votes;
        for (std::size_t k = 0; k <= 2 * reach; ++k) {
            ++votes[before[(i + n + k - reach) % n]];
        }
        joins[i] = std::max_element(votes.begin(), votes.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
    }
}

} // namespace

Result<Freeform> ScanMesh::FitFreeform(const std::vector<int>& triangles, const std::vector<Neighbor>& neighbors, const FreeformOptions& options,
                                       const Progress& progress) const {
    using Out = Result<Freeform>;
    if (std::any_of(triangles.begin(), triangles.end(), [this](int t) { return t < 0 || static_cast<std::size_t>(t) >= corners_.size(); })) {
        return Out::Failure("The scan has changed. Fit the freeform surface again");
    }
    const auto [way, hidden] = ViewOf(triangles);
    double area = 0.0;
    std::vector<char> isMine(corners_.size(), 0);
    std::map<std::uint32_t, double> weights; // By point: a third of the area of its triangles
    std::vector<Vec3> points;
    for (const int each : triangles) {
        const auto t = static_cast<std::size_t>(each);
        isMine[t] = 1;
        area += areas_[t];
        for (const auto i : corners_[t]) {
            weights[i] += areas_[t] / 3.0;
        }
    }
    for (const auto& [i, weight] : weights) {
        points.push_back(points_[i]);
    }
    if (points.size() < 4 || !(area > 0.0)) {
        return Out::Failure("The region is too small for a freeform surface");
    }
    if (hidden > 0.25) {
        return Out::Failure("The region turns over too far for one surface. Divide it first");
    }

    Freeform out;
    auto& surface = out.surface.surface;
    surface.place = {points.front(), way, BestX(way, points)};
    const auto flat = [&surface](const Vec3& p) { return surface.InPlace(p); };
    const double within = options.within > 0.0 ? options.within : isExact_ ? UsualError() : std::max(0.75 * scatter_, 2.0e-5 * size_);
    out.within = within;

    // What the surface has to follow. Points at edges are rounded off by the scanner and don't count.
    std::vector<Height> data, check;
    std::vector<Height> between; // Places inside of large triangles, which are a little off a bent surface themselves
    double lowX = 1.0e300, lowY = 1.0e300, highX = -1.0e300, highY = -1.0e300;
    const auto measure = [&](const Vec3& p) {
        lowX = std::min(lowX, p.x);
        lowY = std::min(lowY, p.y);
        highX = std::max(highX, p.x);
        highY = std::max(highY, p.y);
    };
    for (const auto& [i, weight] : weights) {
        const Vec3 p = flat(points_[i]);
        measure(p);
        const double slant = std::max(0.15, Dot(around_[i].normal, way));
        const bool isRough = !isExact_ && around_[i].crease;
        data.push_back({p.x, p.y, p.z, weight * slant * slant * (isRough ? 0.02 : 1.0) / area});
        if (!isRough) {
            const Vec3 s = isExact_ ? p : flat(around_[i].smooth);
            check.push_back({s.x, s.y, s.z, slant});
        }
    }
    const double width = std::max(highX - lowX, highY - lowY);
    if (isExact_) {
        // Large triangles say little between their corners, but keep the surface from swinging there.
        for (const int each : triangles) {
            const auto& c = corners_[static_cast<std::size_t>(each)];
            const Vec3 a = flat(points_[c[0]]), b = flat(points_[c[1]]), d = flat(points_[c[2]]);
            const double longest = std::max({Norm(Minus(a, b)), Norm(Minus(b, d)), Norm(Minus(d, a))});
            const int parts = std::min(24, static_cast<int>(longest / (0.04 * width)) + 1);
            for (int i = 0; i <= parts; ++i) {
                for (int k = 0; i + k <= parts; ++k) {
                    if (i == parts || k == parts || i + k == 0) {
                        continue; // The corners count in full.
                    }
                    const Vec3 p = Add(Add(Times(a, static_cast<double>(parts - i - k) / parts), b, static_cast<double>(i) / parts), d, static_cast<double>(k) / parts);
                    data.push_back({p.x, p.y, p.z, 0.1 * areas_[static_cast<std::size_t>(each)] / (area * parts * parts)});
                    between.push_back({p.x, p.y, p.z});
                }
            }
        }
    }

    // The borders, with the region on the left. The names of neighbors follow from a first surface that ignores them.
    std::map<std::uint32_t, std::vector<std::uint32_t>> next;
    std::set<std::uint32_t> atOpening; // Where the scan ends
    for (const int each : triangles) {
        const auto t = static_cast<std::size_t>(each);
        for (std::size_t side = 0; side < 3; ++side) {
            const int n = beside_[t][side];
            if (n >= 0 && isMine[static_cast<std::size_t>(n)]) {
                continue;
            }
            next[corners_[t][side]].push_back(corners_[t][(side + 1) % 3]);
            if (n < 0) {
                atOpening.insert({corners_[t][side], corners_[t][(side + 1) % 3]});
            }
        }
    }
    std::vector<Loop> loops;
    while (!next.empty()) {
        Loop loop;
        for (auto it = next.begin(); it != next.end();) {
            loop.points.push_back(it->first);
            const auto to = it->second.back();
            it->second.pop_back();
            if (it->second.empty()) {
                next.erase(it);
            }
            it = next.find(to);
        }
        for (std::size_t i = 0; i < loop.points.size(); ++i) {
            const Vec3 a = flat(points_[loop.points[i]]), b = flat(points_[loop.points[(i + 1) % loop.points.size()]]);
            loop.area += 0.5 * (a.x * b.y - b.x * a.y);
        }
        loop.joins.assign(loop.points.size(), -1);
        if (loop.points.size() > 2) {
            loops.push_back(std::move(loop));
        }
    }
    if (loops.empty()) {
        return Out::Failure("The region has no border. Divide it first");
    }
    std::stable_sort(loops.begin(), loops.end(), [](const Loop& a, const Loop& b) { return std::abs(a.area) > std::abs(b.area); });

    const double extend = options.extend < 0.0 ? 0.04 * width : options.extend;
    out.extend = extend;
    const double usualSide = std::sqrt(4.0 * area / (std::sqrt(3.0) * static_cast<double>(triangles.size())));
    const auto shareOfStep = [&]() { return options.meeting == Meeting::Curvature ? 2.0 : 0.6; };

    /// The least squares surface with pieces of about `step`.
    const auto fit = [&](double step, const std::vector<Height>& fixed) {
        const double margin = extend + step * (1.5 + 1.5 * shareOfStep()) + 1.0e-3 * width;
        const double wideX = highX - lowX + 2.0 * margin, wideY = highY - lowY + 2.0 * margin;
        surface.fromX = lowX - margin;
        surface.fromY = lowY - margin;
        surface.piecesX = std::clamp(static_cast<int>(std::ceil(wideX / step)), 2, kMostPieces);
        surface.piecesY = std::clamp(static_cast<int>(std::ceil(wideY / step)), 2, kMostPieces);
        surface.stepX = wideX / surface.piecesX;
        surface.stepY = wideY / surface.piecesY;
        Solver solver(surface);
        for (const auto& each : data) {
            solver.Add(each);
        }
        for (const auto& each : fixed) {
            solver.Add(each);
        }
        solver.AddBending(3.0e-3 * std::pow(step, 4));
        return solver.Solve(surface.heights);
    };
    /// How far the scan is from it, without the places near a fixed border.
    const auto judge = [&]() {
        std::vector<double> distances;
        double squares = 0.0;
        for (const auto& each : check) {
            const auto at = surface.At(each.x, each.y);
            distances.push_back(std::abs(at.height - each.z) / std::sqrt(1.0 + at.slopeX * at.slopeX + at.slopeY * at.slopeY));
            squares += distances.back() * distances.back();
        }
        out.usual = distances.empty() ? 0.0 : std::sqrt(squares / static_cast<double>(distances.size()));
        out.most = Ranked(std::move(distances), 0.98);
        std::vector<double> swings;
        for (const auto& each : between) {
            const auto at = surface.At(each.x, each.y);
            swings.push_back(std::abs(at.height - each.z) / std::sqrt(1.0 + at.slopeX * at.slopeX + at.slopeY * at.slopeY));
        }
        out.keepsLimit = out.most <= within && Ranked(std::move(swings), 0.98) <= 2.0 * within;
        return out.keepsLimit;
    };
    const double finest = std::max(width / kMostPieces, (isExact_ ? 0.7 : 1.5) * usualSide);
    const auto refine = [&](double from, const std::function<std::vector<Height>(double)>& fixedFor) -> std::optional<double> {
        for (double step = from;; step /= 1.5) {
            step = std::max(step, finest);
            if (progress && !progress(0.0)) {
                return std::nullopt;
            }
            if (!fit(step, fixedFor(step))) {
                return -1.0;
            }
            if (judge() || step <= finest) {
                return step;
            }
        }
    };
    auto step = refine(std::max(0.6 * width, finest), [](double) { return std::vector<Height>{}; });
    if (!step) {
        return Out::Failure("Cancelled");
    }
    if (*step < 0.0) {
        return Out::Failure("No smooth surface fits this region");
    }

    // Where a neighbor lies at the border and faces the same way, the surface runs into it.
    const double nearBy = std::max(3.0 * UsualReach(), 2.0 * within);
    bool joinsAny = false;
    if (options.meeting != Meeting::Apart && !neighbors.empty()) {
        std::set<int> beside;
        for (auto& loop : loops) {
            for (std::size_t i = 0; i < loop.points.size(); ++i) {
                if (atOpening.contains(loop.points[i])) {
                    continue;
                }
                const Vec3& p = points_[loop.points[i]];
                const Vec3 in = flat(p);
                const auto at = surface.At(in.x, in.y);
                const Vec3 y = Cross(way, surface.place.xDir);
                const Vec3 normal = Unit(Add(Add(way, surface.place.xDir, -at.slopeX), y, -at.slopeY));
                double nearest = nearBy;
                for (std::size_t n = 0; n < neighbors.size(); ++n) {
                    const Vec3 &low = neighbors[n].low, &high = neighbors[n].high;
                    if (std::max({low.x - p.x, low.y - p.y, low.z - p.z, p.x - high.x, p.y - high.y, p.z - high.z}) > nearBy) {
                        continue;
                    }
                    const auto foot = neighbors[n].nearest(p);
                    const double away = foot ? Norm(Minus(foot->point, p)) : nearest;
                    if (away < nearest && std::abs(Dot(foot->normal, normal)) > kSmoothCosine) {
                        nearest = away;
                        loop.joins[i] = static_cast<int>(n);
                    }
                }
            }
            beside.insert(loop.joins.begin(), loop.joins.end());
            Settle(loop.joins);
            joinsAny = joinsAny || std::any_of(loop.joins.begin(), loop.joins.end(), [](int j) { return j >= 0; });
        }
        beside.erase(-1);
        out.neighbors.assign(beside.begin(), beside.end());
    }
    // The surface also covers an opening with sharp edges, such as a hole, which is cut out later.
    std::vector<Loop> kept;
    for (std::size_t i = 0; i < loops.size(); ++i) {
        if (i == 0 || std::any_of(loops[i].joins.begin(), loops[i].joins.end(), [](int j) { return j >= 0; })) {
            kept.push_back(loops[i]);
        }
    }

    struct Strip { // A place on a smooth border, and which way leads out
        Vec3 at{};
        double outX = 0.0, outY = 0.0, length = 0.0;
        int joins = -1;
    };
    std::vector<Strip> strips;
    std::vector<BorderSpot> spots;
    std::vector<std::vector<Vec2>> polygons;
    const double spacing = width / 500.0;
    const auto addLine = [&](const Vec3& a, const Vec3& b, int joins) {
        const int parts = static_cast<int>(std::hypot(b.x - a.x, b.y - a.y) / spacing) + 1;
        for (int k = 0; k < parts; ++k) {
            const Vec3 p = Add(a, Minus(b, a), static_cast<double>(k) / parts);
            spots.push_back({p.x, p.y, joins});
        }
    };
    double joined = 0.0, border = 0.0;
    for (const auto& loop : kept) {
        const std::size_t n = loop.points.size();
        std::vector<Vec3> line;
        polygons.emplace_back();
        for (const auto i : loop.points) {
            line.push_back(flat(points_[i]));
            polygons.back().push_back({line.back().x, line.back().y});
        }
        const std::size_t look = std::clamp<std::size_t>(n / 60, 1, 4);
        const auto directionAt = [&](std::size_t i) {
            const Vec3 &a = line[(i + n - look) % n], &b = line[(i + look) % n];
            const double length = std::max(std::hypot(b.x - a.x, b.y - a.y), 1.0e-300);
            return Vec2{(b.x - a.x) / length, (b.y - a.y) / length};
        };
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t after = (i + 1) % n;
            const double length = std::hypot(line[after].x - line[i].x, line[after].y - line[i].y);
            const int joins = loop.joins[i] == loop.joins[after] ? loop.joins[i] : -1;
            addLine(line[i], line[after], joins);
            if (&loop == &kept.front()) {
                border += length;
                joined += joins >= 0 ? length : 0.0;
            }
            if (joins >= 0) {
                const Vec2 along = directionAt(i);
                const int parts = static_cast<int>(length / (0.02 * width)) + 1;
                for (int k = 0; k < parts; ++k) { // Regions are on the left of their borders.
                    strips.push_back({Add(line[i], Minus(line[after], line[i]), (k + 0.5) / parts), along.v, -along.u, length / parts, joins});
                }
            }
            // A smooth border goes on past its end, so that it crosses the surface that comes there.
            const std::size_t before = (i + n - 1) % n;
            for (const int side : {1, -1}) {
                const std::size_t beyond = side > 0 ? after : before;
                if (loop.joins[i] < 0 || loop.joins[beyond] == loop.joins[i]) {
                    continue;
                }
                const Vec2 along = directionAt((i + n + (side > 0 ? n - look : look)) % n);
                const Vec3 to = Add(line[i], Vec3{along.u * side, along.v * side, 0.0}, 1.5 * extend);
                addLine(line[i], to, loop.joins[i]);
            }
        }
    }
    out.joined = border > 0.0 ? joined / border : 0.0;

    double joinReach = 0.0;
    if (joinsAny) {
        const Vec3 y = Cross(way, surface.place.xDir);
        const auto place = surface.place;
        const Freeform apart = out;
        const auto fixedFor = [&](double size) {
            constexpr int kAcross = 5;
            constexpr double kFirm = 2000.0; // Times the weight of the scan
            const double wide = size * shareOfStep();
            // The border of a region is not exact. The surface runs from it into the neighbor over about one piece.
            const double start = std::min(size, 0.1 * width);
            joinReach = start + 0.5 * wide;
            std::vector<Height> fixed;
            for (const auto& strip : strips) {
                for (int k = 0; k < kAcross; ++k) {
                    const double away = start + wide * k / (kAcross - 1);
                    const double px = strip.at.x + strip.outX * away, py = strip.at.y + strip.outY * away;
                    if (IsWithin(polygons, px, py)) {
                        continue; // There, the scan itself says where the surface goes.
                    }
                    // Straight up or down from there to the neighbor, in a few steps along its slope
                    double height = strip.at.z;
                    std::optional<Neighbor::Foot> foot;
                    for (int pass = 0; pass < 8; ++pass) {
                        const Vec3 p = Add(Add(Add(place.origin, place.xDir, px), y, py), way, height);
                        foot = neighbors[static_cast<std::size_t>(strip.joins)].nearest(p);
                        const double up = foot ? Dot(foot->normal, way) : 0.0;
                        if (std::abs(up) < 0.2) {
                            foot.reset();
                            break;
                        }
                        const double change = Dot(Minus(foot->point, p), foot->normal) / up;
                        height += change;
                        if (std::abs(change) < 1.0e-9 * size_) {
                            break;
                        }
                    }
                    if (foot && std::abs(height - strip.at.z) < 3.0 * away + 3.0 * nearBy) {
                        fixed.push_back({px, py, height, kFirm * strip.length * wide / (kAcross * area)});
                    }
                }
            }
            return fixed;
        };
        step = refine(std::max(*step, finest), fixedFor);
        if (!step || *step < 0.0) {
            return Out::Failure(step ? "No smooth surface fits this region" : "Cancelled");
        }
        if (apart.keepsLimit && out.most > 3.0 * within) {
            // The neighbors don't go on where the scan does, so it is better to stay with the scan.
            out = apart;
            out.joined = 0.0;
            for (auto& spot : spots) {
                spot.joins = -1;
            }
        }
    }
    out.surface.outlines = OutlinesAround(polygons, spots, extend, std::max(joinReach, 1.0e-3 * width));
    if (out.surface.outlines.empty()) {
        return Out::Failure("The region is too narrow for a freeform surface");
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::scan
