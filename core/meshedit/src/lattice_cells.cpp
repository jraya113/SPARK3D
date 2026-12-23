#include "lattice_cells.hpp"

#include "vectors.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace spark3d::meshedit {
namespace {

constexpr double kTurn = 2.0 * std::numbers::pi;
/// The hexagons of a honeycomb repeat after this many widths in the other direction.
constexpr double kHexagonRows = std::numbers::sqrt3;

double DistanceToRod(const Vec3& p, const std::array<Vec3, 2>& rod) {
    const Vec3 along = rod[1] - rod[0];
    const double t = std::clamp(Dot(p - rod[0], along) / Dot(along, along), 0.0, 1.0);
    return Distance(p, rod[0] + along * t);
}

std::vector<std::array<Vec3, 2>> RodsOf(LatticeCell cell) {
    std::vector<std::array<Vec3, 2>> rods;
    switch (cell) {
    case LatticeCell::Cross:
        rods = {{{{0, .5, .5}, {1, .5, .5}}}, {{{.5, 0, .5}, {.5, 1, .5}}}, {{{.5, .5, 0}, {.5, .5, 1}}}};
        break;
    case LatticeCell::XCell:
        rods = {{{{0, 0, 0}, {1, 1, 1}}}, {{{1, 0, 0}, {0, 1, 1}}}, {{{0, 1, 0}, {1, 0, 1}}}, {{{0, 0, 1}, {1, 1, 0}}}};
        break;
    case LatticeCell::Octet: {
        // Both diagonals of each side, and the lines between the middles of neighboring sides.
        for (const double at : {0.0, 1.0}) {
            rods.push_back({{{at, 0, 0}, {at, 1, 1}}});
            rods.push_back({{{at, 1, 0}, {at, 0, 1}}});
            rods.push_back({{{0, at, 0}, {1, at, 1}}});
            rods.push_back({{{1, at, 0}, {0, at, 1}}});
            rods.push_back({{{0, 0, at}, {1, 1, at}}});
            rods.push_back({{{1, 0, at}, {0, 1, at}}});
            const Vec3 x{at, .5, .5}, y{.5, at, .5}, z{.5, .5, at};
            const Vec3 otherY{.5, 1.0 - at, .5}, otherZ{.5, .5, 1.0 - at}, otherX{1.0 - at, .5, .5};
            rods.push_back({x, y});
            rods.push_back({x, otherY});
            rods.push_back({y, z});
            rods.push_back({y, otherZ});
            rods.push_back({z, x});
            rods.push_back({z, otherX});
        }
        break;
    }
    default: break;
    }
    return rods;
}

double Fraction(double v) { return v - std::floor(v); }

} // namespace

LatticeCells::LatticeCells(const Lattice& lattice) : cell_(lattice.cell), size_(lattice.size), shift_(lattice.shift) {
    // The axes of the cells after the turns around x, y and z.
    const auto turned = [&](Vec3 v) {
        const auto spin = [](double& a, double& b, double degrees) {
            const double angle = degrees * kTurn / 360.0, c = std::cos(angle), s = std::sin(angle);
            const double first = a * c - b * s;
            b = a * s + b * c;
            a = first;
        };
        spin(v.y, v.z, lattice.turnDeg.x);
        spin(v.z, v.x, lattice.turnDeg.y);
        spin(v.x, v.y, lattice.turnDeg.z);
        return v;
    };
    axes_ = {turned({1, 0, 0}), turned({0, 1, 0}), turned({0, 0, 1})};
    for (auto rod : RodsOf(cell_)) {
        for (auto& end : rod) {
            end = {end.x * size_.x, end.y * size_.y, end.z * size_.z};
        }
        rods_.push_back(rod);
    }
    const bool isSmooth = cell_ == LatticeCell::Gyroid || cell_ == LatticeCell::SchwarzP || cell_ == LatticeCell::SchwarzD;
    if (isSmooth) { // The slope at the wall, on average over it, is about 1.5, 1.4 and 1.5 per turn.
        const double slope = cell_ == LatticeCell::SchwarzP ? 1.4 : 1.5;
        scale_ = std::min({size_.x, size_.y, size_.z}) / (kTurn * slope);
    }
    // One cell in many points gives the level for every share, whatever its shape.
    constexpr int kSide = 48;
    std::vector<double> all;
    all.reserve(static_cast<std::size_t>(kSide) * kSide * kSide);
    const double rows = cell_ == LatticeCell::Honeycomb ? kHexagonRows : 1.0;
    for (int i = 0; i < kSide; ++i) {
        for (int j = 0; j < kSide; ++j) {
            for (int k = 0; k < kSide; ++k) {
                const auto at = [&](int n, double side) { return (n + 0.5) / kSide * side; };
                all.push_back(InCell({at(i, size_.x), at(j, size_.y * rows), at(k, size_.z)}));
            }
        }
    }
    std::sort(all.begin(), all.end());
    constexpr std::size_t kLevels = 200;
    for (std::size_t i = 0; i <= kLevels; ++i) {
        levels_.push_back(i == 0 ? 0.0 : all[std::min(all.size() - 1, i * all.size() / kLevels)]);
    }
}

double LatticeCells::InCell(const Vec3& p) const {
    if (!rods_.empty()) {
        const Vec3 at{Fraction(p.x / size_.x) * size_.x, Fraction(p.y / size_.y) * size_.y, Fraction(p.z / size_.z) * size_.z};
        double nearest = std::numeric_limits<double>::max();
        for (const auto& rod : rods_) {
            nearest = std::min(nearest, DistanceToRod(at, rod));
        }
        return nearest;
    }
    if (cell_ == LatticeCell::DiamondWall) {
        // Walls through the corners of the cell, along both diagonals. Their distance to the point.
        const double u = Fraction(p.x / size_.x), v = Fraction(p.y / size_.y);
        const double width = size_.x * size_.y / std::hypot(size_.x, size_.y);
        const double first = std::abs(u - v), second = std::abs(u + v - 1.0);
        const auto toWall = [](double d) { return std::min(d, 1.0 - d); };
        return std::min(toWall(first), toWall(second)) * width;
    }
    if (cell_ == LatticeCell::Honeycomb) {
        // The middles of the hexagons lie at the corners and in the center of a cell of 1 by sqrt(3).
        const double x = p.x / size_.x, y = p.y / size_.y;
        const auto inside = [&](double cx, double cy) { // How far it is to the nearest side, in widths
            const double dx = std::abs(x - cx - std::round(x - cx));
            const double dy = std::abs(y - cy - std::round((y - cy) / kHexagonRows) * kHexagonRows);
            return 0.5 - std::max(dx, 0.5 * dx + 0.5 * std::numbers::sqrt3 * dy);
        };
        return std::max(0.0, std::max(inside(0.0, 0.0), inside(0.5, 0.5 * kHexagonRows))) * std::min(size_.x, size_.y);
    }
    const double x = kTurn * p.x / size_.x, y = kTurn * p.y / size_.y, z = kTurn * p.z / size_.z;
    const double sx = std::sin(x), cx = std::cos(x), sy = std::sin(y), cy = std::cos(y), sz = std::sin(z), cz = std::cos(z);
    switch (cell_) {
    case LatticeCell::SchwarzP: return std::abs(cx + cy + cz);
    case LatticeCell::SchwarzD: return std::abs(sx * sy * sz + sx * cy * cz + cx * sy * cz + cx * cy * sz);
    default: return std::abs(sx * cy + sy * cz + sz * cx);
    }
}

double LatticeCells::At(const Vec3& p) const {
    const Vec3 from = p - shift_;
    return InCell({Dot(from, axes_[0]), Dot(from, axes_[1]), Dot(from, axes_[2])});
}

double LatticeCells::LevelFor(double solidity) const {
    const double at = std::clamp(solidity, 0.0, 1.0) * static_cast<double>(levels_.size() - 1);
    const auto below = std::min(static_cast<std::size_t>(at), levels_.size() - 2);
    const double part = at - static_cast<double>(below);
    return levels_[below] * (1.0 - part) + levels_[below + 1] * part;
}

} // namespace spark3d::meshedit
