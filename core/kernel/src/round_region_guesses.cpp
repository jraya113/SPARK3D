#include "round_region_parts.hpp"

#include <math_Jacobi.hxx>
#include <math_Matrix.hxx>
#include <math_Vector.hxx>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

// Guesses which round surface fits a few facets, and improves it with more of them.
namespace spark3d::kernel::round_regions {

namespace {

/// Solves a small system by elimination. False when it has no single answer.
template <std::size_t N>
bool Solve(std::array<std::array<double, N>, N> a, std::array<double, N> b, std::array<double, N>& x) {
    for (std::size_t c = 0; c < N; ++c) {
        std::size_t best = c;
        for (std::size_t r = c + 1; r < N; ++r) {
            best = std::abs(a[r][c]) > std::abs(a[best][c]) ? r : best;
        }
        if (!(std::abs(a[best][c]) > 1.0e-14)) {
            return false;
        }
        std::swap(a[c], a[best]);
        std::swap(b[c], b[best]);
        for (std::size_t r = c + 1; r < N; ++r) {
            const double f = a[r][c] / a[c][c];
            for (std::size_t k = c; k < N; ++k) {
                a[r][k] -= f * a[c][k];
            }
            b[r] -= f * b[c];
        }
    }
    for (std::size_t c = N; c-- > 0;) {
        double sum = b[c];
        for (std::size_t k = c + 1; k < N; ++k) {
            sum -= a[c][k] * x[k];
        }
        x[c] = sum / a[c][c];
    }
    return true;
}

/// The circle that fits flat points best: middle and radius.
std::optional<std::array<double, 3>> FitCircle(const std::vector<std::pair<double, double>>& points) {
    double mx = 0.0;
    double my = 0.0;
    for (const auto& [x, y] : points) {
        mx += x / static_cast<double>(points.size());
        my += y / static_cast<double>(points.size());
    }
    double size = 0.0;
    for (const auto& [x, y] : points) {
        size = std::max(size, std::hypot(x - mx, y - my));
    }
    if (points.size() < 3 || !(size > 0.0)) {
        return std::nullopt;
    }
    std::array<std::array<double, 3>, 3> a{};
    std::array<double, 3> b{};
    for (const auto& [px, py] : points) {
        const std::array<double, 3> row{(px - mx) / size, (py - my) / size, 1.0};
        const double square = row[0] * row[0] + row[1] * row[1];
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t k = 0; k < 3; ++k) {
                a[i][k] += row[i] * row[k];
            }
            b[i] += row[i] * square;
        }
    }
    std::array<double, 3> x{};
    if (!Solve(a, b, x)) {
        return std::nullopt;
    }
    const double radius = std::sqrt(std::max(0.0, x[2] + 0.25 * (x[0] * x[0] + x[1] * x[1])));
    return std::array<double, 3>{mx + 0.5 * x[0] * size, my + 0.5 * x[1] * size, radius * size};
}

} // namespace

std::vector<Index> Finder::PointsOf(const std::vector<Index>& facets) const {
    std::vector<Index> points;
    for (const Index f : facets) {
        points.insert(points.end(), facets_[f].points.begin(), facets_[f].points.end());
    }
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
    return points;
}

std::optional<RoundRegion> Finder::BestAt(Index seed, bool bothWays) {
    std::vector<RoundSurface> guesses;
    const auto near = SmoothNeighbours(seed);
    for (const Index other : near) {
        if (bothWays) {
            GuessSphere(seed, other, guesses);
            continue;
        }
        GuessCylinder(seed, other, guesses);
        for (const Index third : near) {
            if (third > other) {
                GuessCone(seed, other, third, guesses);
            }
        }
        for (const Index third : SmoothNeighbours(other)) {
            if (third != seed) {
                GuessCone(seed, other, third, guesses);
            }
        }
    }
    GuessFromPatch(seed, bothWays, guesses);
    std::optional<RoundRegion> best;
    for (auto& guess : guesses) {
        const double side = SideOf(guess, seed);
        auto region = Grow(guess, side, seed, TiltLimit(guess.kind));
        if (region.size() < 3) {
            continue;
        }
        if (!Improve(guess, region)) {
            continue;
        }
        std::vector<double> tilts;
        region = Grow(guess, side, seed, TiltLimit(guess.kind), &tilts);
        // A flat cut off a shaft has its corners on the shaft too, but is wider than the facets.
        if (tilts.size() >= 3) {
            std::nth_element(tilts.begin(), tilts.begin() + static_cast<std::ptrdiff_t>(tilts.size() / 2), tilts.end());
            const bool oneWay = guess.kind == Kind::Cylinder || guess.kind == Kind::Cone;
            const double usual = (oneWay ? 1.7 : 2.8) * tilts[tilts.size() / 2] + 0.3 * kDegree;
            if (usual < TiltLimit(guess.kind)) {
                region = Grow(guess, side, seed, usual);
            }
        }
        if ((best && region.size() <= best->facets.size()) || !IsConvincing(guess, region)) {
            continue;
        }
        best = RoundRegion{guess, side < 0.0, std::move(region)};
    }
    if (best) {
        MakeEven(best->surface, PointsOf(best->facets));
    }
    return best;
}

void Finder::GuessCylinder(Index a, Index b, std::vector<RoundSurface>& out) const {
    const gp_Vec axis = facets_[a].normal.Crossed(facets_[b].normal);
    if (axis.Magnitude() < 1.0e-3) {
        return;
    }
    const gp_Ax3 place = PlaceAround(facets_[a].middle, axis);
    std::vector<std::pair<double, double>> flat;
    for (const Index f : {a, b}) {
        for (const Index p : facets_[f].points) {
            const gp_Vec from(place.Location(), mesh_.points[p]);
            flat.emplace_back(from.Dot(gp_Vec(place.XDirection())), from.Dot(gp_Vec(place.YDirection())));
        }
    }
    if (const auto circle = FitCircle(flat)) {
        const auto& [x, y, radius] = *circle;
        const gp_Pnt middle = place.Location().Translated(gp_Vec(place.XDirection()) * x + gp_Vec(place.YDirection()) * y);
        out.push_back({Kind::Cylinder, PlaceAround(middle, axis), radius, 0.0});
    }
}

void Finder::GuessSphere(Index a, Index b, std::vector<RoundSurface>& out) const {
    const auto points = PointsOf({a, b});
    const gp_Pnt middle = facets_[a].middle;
    double size = 0.0;
    for (const Index p : points) {
        size = std::max(size, middle.Distance(mesh_.points[p]));
    }
    std::array<std::array<double, 4>, 4> m{};
    std::array<double, 4> r{};
    for (const Index p : points) {
        const gp_Vec v = gp_Vec(middle, mesh_.points[p]) / size;
        const std::array<double, 4> row{v.X(), v.Y(), v.Z(), 1.0};
        for (std::size_t i = 0; i < 4; ++i) {
            for (std::size_t k = 0; k < 4; ++k) {
                m[i][k] += row[i] * row[k];
            }
            r[i] += row[i] * v.SquareMagnitude();
        }
    }
    std::array<double, 4> x{};
    if (points.size() < 4 || !Solve(m, r, x)) {
        return;
    }
    const gp_Vec to(0.5 * x[0], 0.5 * x[1], 0.5 * x[2]);
    const double square = x[3] + to.SquareMagnitude();
    if (square > 0.0) {
        out.push_back({Kind::Sphere, PlaceAround(middle.Translated(to * size), gp_Vec(0, 0, 1)), std::sqrt(square) * size, 0.0});
    }
}

void Finder::GuessCone(Index a, Index b, Index c, std::vector<RoundSurface>& out) const {
    const std::array<const Facet*, 3> f{&facets_[a], &facets_[b], &facets_[c]};
    // The planes of the facets meet at the tip, and lean the same way from the axis.
    gp_Vec axis = (f[0]->normal - f[1]->normal).Crossed(f[1]->normal - f[2]->normal);
    if (axis.Magnitude() < 1.0e-6) {
        return;
    }
    axis.Normalize();
    std::array<std::array<double, 3>, 3> m{};
    std::array<double, 3> r{};
    for (std::size_t i = 0; i < 3; ++i) {
        m[i] = {f[i]->normal.X(), f[i]->normal.Y(), f[i]->normal.Z()};
        r[i] = f[i]->normal.Dot(gp_Vec(f[0]->middle, f[i]->middle));
    }
    std::array<double, 3> x{};
    if (!Solve(m, r, x)) {
        return;
    }
    const gp_Pnt tip = f[0]->middle.Translated(gp_Vec(x[0], x[1], x[2]));
    if (gp_Vec(tip, f[0]->middle).Dot(axis) < 0.0) {
        axis.Reverse();
    }
    const gp_Pnt corner = mesh_.points[*std::max_element(f[0]->points.begin(), f[0]->points.end(), [&](Index p, Index q) {
        return mesh_.points[p].SquareDistance(tip) < mesh_.points[q].SquareDistance(tip);
    })];
    const auto [z, away] = AlongAndAway(PlaceAround(tip, axis), corner);
    const double angle = std::atan2(away, z);
    if (angle < 0.2 * kDegree || angle > 89.0 * kDegree) {
        return;
    }
    out.push_back({Kind::Cone, PlaceAround(tip.Translated(axis * z), axis), away, angle});
}

void Finder::GuessFromPatch(Index seed, bool torus, std::vector<RoundSurface>& out) {
    // Facets around the seed that are about as large as it is
    std::vector<Index> patch{seed};
    ++stamp_;
    seen_[seed] = stamp_;
    std::size_t begin = 0;
    // The facets of a rounded edge follow each other in one row, so it takes more steps to get enough.
    for (int ring = 0; ring < 2 || (!torus && ring < 8 && patch.size() < 12 && begin < patch.size()); ++ring) {
        const std::size_t end = patch.size();
        for (std::size_t i = begin; i < end; ++i) {
            for (const Index other : SmoothNeighbours(patch[i])) {
                const double ratio = facets_[other].area / facets_[seed].area;
                if (seen_[other] != stamp_ && ratio < 3.0 && ratio > 0.1) {
                    seen_[other] = stamp_;
                    patch.push_back(other);
                }
            }
        }
        begin = end;
    }
    if (patch.size() < 6 || patch.size() > 60) {
        return;
    }
    if (torus) {
        GuessTorus(seed, patch, out);
    } else {
        GuessConeOver(seed, patch, out);
    }
}

void Finder::GuessConeOver(Index seed, const std::vector<Index>& patch, std::vector<RoundSurface>& out) const {
    gp_Vec mean;
    for (const Index f : patch) {
        mean += facets_[f].normal / static_cast<double>(patch.size());
    }
    math_Matrix m(1, 3, 1, 3, 0.0);
    std::array<std::array<double, 3>, 3> planes{};
    std::array<double, 3> r{};
    const gp_Pnt middle = facets_[seed].middle;
    for (const Index f : patch) {
        const gp_XYZ n = facets_[f].normal.XYZ();
        const gp_XYZ d = n - mean.XYZ();
        for (int i = 1; i <= 3; ++i) {
            for (int k = 1; k <= 3; ++k) {
                m(i, k) += d.Coord(i) * d.Coord(k);
                planes[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(k - 1)] += n.Coord(i) * n.Coord(k);
            }
            r[static_cast<std::size_t>(i - 1)] += n.Coord(i) * n.Dot(gp_Vec(middle, facets_[f].middle).XYZ());
        }
    }
    const math_Jacobi solver(m);
    std::array<double, 3> x{};
    if (!solver.IsDone()) {
        return;
    }
    int least = 1;
    for (int i = 2; i <= 3; ++i) {
        least = std::abs(solver.Value(i)) < std::abs(solver.Value(least)) ? i : least;
    }
    math_Vector v(1, 3);
    solver.Vector(least, v);
    gp_Vec axis(v(1), v(2), v(3));
    const auto points = PointsOf(patch);
    const auto add = [&](RoundSurface guess) {
        if (Refine(guess, points)) {
            out.push_back(guess);
        }
    };
    const gp_Ax3 place = PlaceAround(middle, axis);
    std::vector<std::pair<double, double>> flat;
    for (const Index p : points) {
        const gp_Vec from(middle, mesh_.points[p]);
        flat.emplace_back(from.Dot(gp_Vec(place.XDirection())), from.Dot(gp_Vec(place.YDirection())));
    }
    if (const auto circle = FitCircle(flat)) {
        const auto& [cx, cy, radius] = *circle;
        add({Kind::Cylinder, PlaceAround(middle.Translated(gp_Vec(place.XDirection()) * cx + gp_Vec(place.YDirection()) * cy), axis),
             radius, 0.0});
    }
    if (!Solve(planes, r, x)) {
        return;
    }
    const gp_Pnt tip = middle.Translated(gp_Vec(x[0], x[1], x[2]));
    if (gp_Vec(tip, middle).Dot(axis) < 0.0) {
        axis.Reverse();
    }
    const auto [z, away] = AlongAndAway(PlaceAround(tip, axis), middle);
    const double angle = std::atan2(away, z);
    if (angle > 0.2 * kDegree && angle < 89.0 * kDegree) {
        add({Kind::Cone, PlaceAround(tip.Translated(axis * z), axis), away, angle});
    }
}

void Finder::GuessTorus(Index seed, const std::vector<Index>& patch, std::vector<RoundSurface>& out) const {
    if (patch.size() < 8) {
        return;
    }
    // Every line across a surface that was turned around an axis meets the axis.
    const gp_Pnt middle = facets_[seed].middle;
    const auto points = PointsOf(patch);
    double size = 0.0;
    for (const Index p : points) {
        size = std::max(size, middle.Distance(mesh_.points[p]));
    }
    math_Matrix m(1, 6, 1, 6, 0.0);
    for (const Index f : patch) {
        const gp_Vec n = facets_[f].normal;
        const gp_Vec turn = (gp_Vec(middle, facets_[f].middle) / size).Crossed(n);
        const std::array<double, 6> row{turn.X(), turn.Y(), turn.Z(), n.X(), n.Y(), n.Z()};
        for (int i = 1; i <= 6; ++i) {
            for (int k = 1; k <= 6; ++k) {
                m(i, k) += row[static_cast<std::size_t>(i - 1)] * row[static_cast<std::size_t>(k - 1)];
            }
        }
    }
    const math_Jacobi solver(m);
    if (!solver.IsDone()) {
        return;
    }
    int least = 1;
    for (int i = 2; i <= 6; ++i) {
        least = std::abs(solver.Value(i)) < std::abs(solver.Value(least)) ? i : least;
    }
    math_Vector v(1, 6);
    solver.Vector(least, v);
    const gp_Vec axis(v(1), v(2), v(3));
    const gp_Vec shift(v(4), v(5), v(6));
    if (axis.Magnitude() < 1.0e-3) {
        return;
    }
    const gp_Pnt on = middle.Translated(axis.Crossed(shift) * (size / axis.SquareMagnitude()));
    const gp_Ax3 place = PlaceAround(on, axis);
    std::vector<std::pair<double, double>> flat;
    for (const Index p : points) {
        flat.push_back(AlongAndAway(place, mesh_.points[p]));
    }
    const auto circle = FitCircle(flat);
    if (!circle) {
        return;
    }
    const auto& [z, major, minor] = *circle;
    RoundSurface guess{Kind::Torus, PlaceAround(on.Translated(gp_Vec(place.Direction()) * z), axis), major, minor};
    if (!(major > 0.0) || major > 100.0 * size || minor > 100.0 * size) {
        return;
    }
    // Facets with three corners lean a little, so the first guess is not exact.
    Refine(guess, points);
    out.push_back(guess);
}

RoundSurface Finder::Changed(const RoundSurface& s, const std::array<double, 7>& by) {
    const gp_Vec x(s.place.XDirection());
    const gp_Vec y(s.place.YDirection());
    const gp_Vec z(s.place.Direction());
    RoundSurface out = s;
    out.place = PlaceAround(s.place.Location().Translated(x * by[0] + y * by[1] + z * by[2]), z + x * by[3] + y * by[4]);
    out.radius += by[5];
    out.second += by[6];
    return out;
}

bool Finder::Refine(RoundSurface& surface, const std::vector<Index>& points, bool fixRadius, bool fixSecond) const {
    double size = 0.0;
    for (const Index p : points) {
        size = std::max(size, mesh_.points[points.front()].Distance(mesh_.points[p]));
    }
    const bool turns = surface.kind != Kind::Sphere;
    const bool slides = surface.kind == Kind::Sphere || surface.kind == Kind::Torus;
    const bool hasSecond = surface.kind == Kind::Cone || surface.kind == Kind::Torus;
    const auto error = [&](const RoundSurface& s) {
        double sum = 0.0;
        for (const Index p : points) {
            sum += std::pow(s.Distance(mesh_.points[p]), 2);
        }
        return sum;
    };
    double now = error(surface);
    double damping = 1.0e-6;
    for (int round = 0; round < 25; ++round) {
        const double step = 1.0e-6;
        const std::array<double, 7> scales{size, size, slides ? size : 0.0, turns ? 1.0 : 0.0, turns ? 1.0 : 0.0,
                                           fixRadius ? 0.0 : size, !hasSecond || fixSecond ? 0.0 : surface.kind == Kind::Cone ? 1.0
                                                                                                                              : size};
        std::array<std::array<double, 7>, 7> a{};
        std::array<double, 7> b{};
        std::array<std::optional<std::pair<RoundSurface, RoundSurface>>, 7> moved;
        for (std::size_t i = 0; i < 7; ++i) {
            if (scales[i] > 0.0) {
                std::array<double, 7> up{};
                std::array<double, 7> down{};
                up[i] = step * scales[i];
                down[i] = -step * scales[i];
                moved[i] = {Changed(surface, up), Changed(surface, down)};
            }
        }
        for (const Index p : points) {
            std::array<double, 7> row{};
            for (std::size_t i = 0; i < 7; ++i) {
                if (moved[i]) {
                    row[i] = (moved[i]->first.Distance(mesh_.points[p]) - moved[i]->second.Distance(mesh_.points[p])) / (2.0 * step);
                }
            }
            const double d = surface.Distance(mesh_.points[p]);
            for (std::size_t i = 0; i < 7; ++i) {
                for (std::size_t k = 0; k < 7; ++k) {
                    a[i][k] += row[i] * row[k];
                }
                b[i] -= row[i] * d;
            }
        }
        double largest = 0.0;
        for (std::size_t i = 0; i < 7; ++i) {
            largest = std::max(largest, a[i][i]);
        }
        for (std::size_t i = 0; i < 7; ++i) {
            a[i][i] += damping * largest + 1.0e-12;
        }
        std::array<double, 7> x{};
        if (!Solve(a, b, x)) {
            return false;
        }
        for (std::size_t i = 0; i < 7; ++i) {
            x[i] *= scales[i];
        }
        const RoundSurface next = Changed(surface, x);
        const double then = error(next);
        if (!std::isfinite(then)) {
            return false;
        }
        if (then < now) {
            const bool done = now - then < 1.0e-6 * now;
            surface = next;
            now = then;
            damping = std::max(1.0e-12, damping * 0.1);
            if (done) {
                break;
            }
        } else if ((damping *= 20.0) > 1.0) {
            break;
        }
    }
    return surface.radius > 0.0 && (surface.kind != Kind::Torus || surface.second > 0.0) &&
           (surface.kind != Kind::Cone || (surface.second > 0.05 * kDegree && surface.second < 89.5 * kDegree));
}

bool Finder::Improve(RoundSurface& surface, const std::vector<Index>& region) const {
    auto points = PointsOf(region);
    if (points.size() > 4000) { // Enough to know it, and each one takes time.
        std::vector<Index> some;
        const std::size_t skip = points.size() / 2000;
        for (std::size_t i = 0; i < points.size(); i += skip) {
            some.push_back(points[i]);
        }
        points = std::move(some);
    }
    if (!Refine(surface, points)) {
        return false;
    }
    if (surface.kind == Kind::Cone || surface.kind == Kind::Cylinder) {
        double low = 1.0e300;
        double high = -1.0e300;
        for (const Index p : points) {
            const double z = AlongAndAway(surface.place, mesh_.points[p]).first;
            low = std::min(low, z);
            high = std::max(high, z);
        }
        const double middle = 0.5 * (low + high);
        surface.place.SetLocation(surface.place.Location().Translated(gp_Vec(surface.place.Direction()) * middle));
        if (surface.kind == Kind::Cone) {
            surface.radius += middle * std::tan(surface.second);
        }
    }
    return surface.radius > 2.0 * tolerance_ && (surface.kind != Kind::Torus || (surface.second > 2.0 * tolerance_ &&
                                                                                 surface.radius > surface.second * 1.0001));
}

} // namespace spark3d::kernel::round_regions
