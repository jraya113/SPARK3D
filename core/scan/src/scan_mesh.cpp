// What the surface around each point of a scan tells: its direction, how much the points scatter, and edges.
#include "in_parts.hpp"
#include "shapes.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <unordered_map>
#include <utility>

namespace spark3d::scan {

namespace {

constexpr std::size_t kAround = 36; // Points that a small piece of the surface is fitted to

struct PlaceHash {
    std::size_t operator()(const Vec3& p) const {
        const std::hash<double> hash;
        return hash(p.x) * 73856093U ^ hash(p.y) * 19349663U ^ hash(p.z) * 83492791U;
    }
};
struct SamePlace {
    bool operator()(const Vec3& a, const Vec3& b) const { return a.x == b.x && a.y == b.y && a.z == b.z; }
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

/// Solves the six equations of a small bowl or saddle: height = a + b x + c y + d x x + e x y + f y y.
bool SolveSix(std::array<std::array<double, 7>, 6>& m) {
    for (std::size_t col = 0; col < 6; ++col) {
        std::size_t best = col;
        for (std::size_t row = col + 1; row < 6; ++row) {
            best = std::abs(m[row][col]) > std::abs(m[best][col]) ? row : best;
        }
        if (std::abs(m[best][col]) < 1.0e-9) {
            return false;
        }
        std::swap(m[col], m[best]);
        for (std::size_t row = 0; row < 6; ++row) {
            if (row != col) {
                const double factor = m[row][col] / m[col][col];
                for (std::size_t k = col; k < 7; ++k) {
                    m[row][k] -= factor * m[col][k];
                }
            }
        }
    }
    for (std::size_t row = 0; row < 6; ++row) {
        m[row][6] /= m[row][row];
    }
    return true;
}

} // namespace

ScanMesh::ScanMesh(const Triangles& mesh) {
    // Points at the same place become one, and every triangle stays, so that their numbers do not change.
    std::unordered_map<Vec3, std::uint32_t, PlaceHash, SamePlace> known;
    known.reserve(mesh.points.size());
    std::vector<std::uint32_t> now(mesh.points.size());
    for (std::size_t i = 0; i < mesh.points.size(); ++i) {
        const auto [at, isNew] = known.try_emplace(mesh.points[i], static_cast<std::uint32_t>(points_.size()));
        if (isNew) {
            points_.push_back(mesh.points[i]);
        }
        now[i] = at->second;
    }
    corners_.reserve(mesh.corners.size());
    for (const auto& c : mesh.corners) {
        corners_.push_back({now[c[0]], now[c[1]], now[c[2]]});
    }

    Vec3 low{1.0e300, 1.0e300, 1.0e300};
    Vec3 high{-1.0e300, -1.0e300, -1.0e300};
    for (const auto& p : points_) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    size_ = points_.empty() ? 0.0 : Norm(Minus(high, low));

    struct Side {
        std::uint32_t from, to;
        int triangle, side;
    };
    std::vector<Side> sides;
    sides.reserve(3 * corners_.size());
    areas_.reserve(corners_.size());
    double length = 0.0;
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        const auto& c = corners_[t];
        areas_.push_back(0.5 * Norm(Cross(Minus(points_[c[1]], points_[c[0]]), Minus(points_[c[2]], points_[c[0]]))));
        area_ += areas_.back();
        for (int side = 0; side < 3; ++side) {
            const std::uint32_t a = c[static_cast<std::size_t>(side)], b = c[static_cast<std::size_t>((side + 1) % 3)];
            length += Norm(Minus(points_[a], points_[b]));
            sides.push_back({std::min(a, b), std::max(a, b), static_cast<int>(t), side});
        }
    }
    spacing_ = sides.empty() ? 0.0 : length / static_cast<double>(sides.size());
    std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) {
        return std::pair{a.from, a.to} != std::pair{b.from, b.to} ? std::pair{a.from, a.to} < std::pair{b.from, b.to} : a.triangle < b.triangle;
    });
    beside_.assign(corners_.size(), {-1, -1, -1});
    std::vector<std::pair<std::uint32_t, std::uint32_t>> edges;
    for (std::size_t i = 0; i < sides.size();) {
        std::size_t end = i;
        while (end < sides.size() && sides[end].from == sides[i].from && sides[end].to == sides[i].to) {
            ++end;
        }
        if (end - i == 2) {
            beside_[static_cast<std::size_t>(sides[i].triangle)][static_cast<std::size_t>(sides[i].side)] = sides[i + 1].triangle;
            beside_[static_cast<std::size_t>(sides[i + 1].triangle)][static_cast<std::size_t>(sides[i + 1].side)] = sides[i].triangle;
        }
        if (sides[i].from != sides[i].to) {
            edges.emplace_back(sides[i].from, sides[i].to);
        }
        i = end;
    }
    firstNext_.assign(points_.size() + 1, 0);
    for (const auto& [a, b] : edges) {
        ++firstNext_[a + 1];
        ++firstNext_[b + 1];
    }
    std::partial_sum(firstNext_.begin(), firstNext_.end(), firstNext_.begin());
    next_.resize(2 * edges.size());
    auto fill = firstNext_;
    for (const auto& [a, b] : edges) {
        next_[fill[a]++] = b;
        next_[fill[b]++] = a;
    }
    isExact_ = LooksExact();
    if (isExact_) {
        ExamineExact();
    } else {
        Examine();
    }
}

Vec3 ScanMesh::NormalOf(std::size_t triangle) const {
    const auto& c = corners_[triangle];
    return Unit(Cross(Minus(points_[c[1]], points_[c[0]]), Minus(points_[c[2]], points_[c[0]])));
}

bool ScanMesh::LooksExact() const {
    // Neighbors in one plane, up to the rounding of the file. On a scan, that happens by chance only: less than
    // 5 % of the surface on all scans that were tried, and more than 17 % on all meshes from programs.
    constexpr double kLeastShare = 0.12;
    const double flat = 2.0e-6 * size_;
    double exact = 0.0;
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        if (!(areas_[t] > 0.0)) {
            continue;
        }
        const Vec3 normal = NormalOf(t);
        const Vec3& origin = points_[corners_[t][0]];
        const bool goesOn = std::any_of(beside_[t].begin(), beside_[t].end(), [&](int n) {
            if (n < 0 || Dot(normal, NormalOf(static_cast<std::size_t>(n))) < 0.99) {
                return false;
            }
            const auto& c = corners_[static_cast<std::size_t>(n)];
            return std::all_of(c.begin(), c.end(), [&](std::uint32_t i) { return std::abs(Dot(normal, Minus(points_[i], origin))) < flat; });
        });
        exact += goesOn ? areas_[t] : 0.0;
    }
    return exact > kLeastShare * area_;
}

void ScanMesh::ExamineExact() {
    std::vector<double> sides;
    sides.reserve(corners_.size());
    around_.assign(points_.size(), {});
    for (std::size_t i = 0; i < points_.size(); ++i) {
        around_[i].smooth = points_[i];
    }
    const double thin = 1.0e-5 * size_; // Such narrow triangles do not know where they face
    const auto isThin = [&](std::size_t t) {
        const auto& c = corners_[t];
        const double longest = std::max({Norm(Minus(points_[c[0]], points_[c[1]])), Norm(Minus(points_[c[1]], points_[c[2]])),
                                         Norm(Minus(points_[c[2]], points_[c[0]]))});
        return 2.0 * areas_[t] <= thin * longest;
    };
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        const auto& c = corners_[t];
        sides.push_back(Norm(Minus(points_[c[0]], points_[c[1]])));
        if (isThin(t)) {
            continue;
        }
        const Vec3 normal = NormalOf(t);
        for (std::size_t side = 0; side < 3; ++side) {
            // By angle, because the triangles of one face have very different sizes.
            const Vec3 a = Unit(Minus(points_[c[(side + 1) % 3]], points_[c[side]]));
            const Vec3 b = Unit(Minus(points_[c[(side + 2) % 3]], points_[c[side]]));
            around_[c[side]].normal = Add(around_[c[side]].normal, normal, std::acos(std::clamp(Dot(a, b), -1.0, 1.0)));
            const int n = beside_[t][side];
            if (n >= 0 && !isThin(static_cast<std::size_t>(n)) && Dot(normal, NormalOf(static_cast<std::size_t>(n))) < kSharpCosine) {
                around_[c[side]].crease = around_[c[(side + 1) % 3]].crease = true;
            }
        }
    }
    for (auto& each : around_) {
        each.normal = Unit(each.normal);
    }
    spacing_ = Ranked(sides, 0.5);
}

/// Fits a small bowl or saddle to the `count` points around a point. False where that is not possible.
bool ScanMesh::Bowl(std::size_t i, std::size_t count, Point& here, Group& around) const {
    auto& group = around.points;
    const Vec3 outwards = here.normal;
    // Along the mesh, so that the other side of a thin wall does not count.
    around.seen.resize(points_.size(), 0);
    around.seen[i] = ++around.round;
    group.assign(1, static_cast<std::uint32_t>(i));
    for (std::size_t at = 0; at < group.size() && group.size() < count; ++at) {
        for (std::size_t k = firstNext_[group[at]]; k < firstNext_[group[at] + 1]; ++k) {
            if (around.seen[next_[k]] != around.round) {
                around.seen[next_[k]] = around.round;
                group.push_back(next_[k]);
            }
        }
    }
    if (group.size() < 12) {
        return false;
    }
    Vec3 middle;
    for (const auto k : group) {
        middle = Add(middle, points_[k]);
    }
    middle = Times(middle, 1.0 / static_cast<double>(group.size()));
    std::array<double, 6> sums{};
    for (const auto k : group) {
        const Vec3 d = Minus(points_[k], middle);
        sums[0] += d.x * d.x;
        sums[1] += d.x * d.y;
        sums[2] += d.x * d.z;
        sums[3] += d.y * d.y;
        sums[4] += d.y * d.z;
        sums[5] += d.z * d.z;
    }
    const auto spread = SpreadOf(sums);
    const Vec3 w = Dot(spread.axes[0], outwards) < 0.0 ? Times(spread.axes[0], -1.0) : spread.axes[0];
    const Vec3 u = spread.axes[2];
    const Vec3 v = Cross(w, u);
    const double reach = std::sqrt(spread.amounts[2] / static_cast<double>(group.size())) + 1.0e-300;
    std::array<std::array<double, 7>, 6> m{};
    const auto rowOf = [&](std::uint32_t k) {
        const Vec3 d = Minus(points_[k], points_[i]);
        const double x = Dot(d, u) / reach, y = Dot(d, v) / reach;
        return std::array<double, 7>{1.0, x, y, x * x, x * y, y * y, Dot(d, w) / reach};
    };
    for (const auto k : group) {
        const auto row = rowOf(k);
        for (std::size_t a = 0; a < 6; ++a) {
            for (std::size_t b = 0; b < 7; ++b) {
                m[a][b] += row[a] * row[b];
            }
        }
    }
    if (!SolveSix(m)) {
        return false;
    }
    double squares = 0.0;
    for (const auto k : group) {
        const auto row = rowOf(k);
        double left = row[6];
        for (std::size_t a = 0; a < 6; ++a) {
            left -= m[a][6] * row[a];
        }
        squares += left * left;
    }
    here.spread = reach * std::sqrt(squares / static_cast<double>(group.size() - 6));
    here.smooth = Add(points_[i], w, reach * m[0][6]);
    here.normal = Unit(Add(Add(w, u, -m[1][6]), v, -m[2][6]));
    return true;
}

void ScanMesh::Examine() {
    around_.assign(points_.size(), {});
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        const auto& c = corners_[t];
        const Vec3 n = Cross(Minus(points_[c[1]], points_[c[0]]), Minus(points_[c[2]], points_[c[0]]));
        for (const auto i : c) {
            around_[i].normal = Add(around_[i].normal, n);
        }
    }
    InParts(points_.size(), [this](std::size_t first, std::size_t last) {
        Group group;
        for (std::size_t i = first; i < last; ++i) {
            Point& here = around_[i];
            here.smooth = points_[i];
            here.normal = Unit(here.normal);
            here.crease = !Bowl(i, kAround, here, group);
        }
    });
    std::vector<double> spreads;
    for (const auto& each : around_) {
        if (!each.crease) {
            spreads.push_back(each.spread);
        }
    }
    noise_ = Ranked(spreads, 0.5);

    // The errors of real scanners also go up and down in slow waves. Those only show over wider places.
    constexpr std::size_t kPlaces = 800;
    const auto spreadOver = [&](std::size_t count) {
        std::vector<double> wide(std::min(kPlaces, points_.size()), -1.0);
        InParts(wide.size(), [&](std::size_t first, std::size_t last) {
            Group group;
            for (std::size_t k = first; k < last; ++k) {
                const std::size_t i = k * points_.size() / wide.size();
                Point here = around_[i];
                if (Bowl(i, count, here, group)) {
                    wide[k] = here.spread;
                }
            }
        });
        std::erase(wide, -1.0);
        // Edges and strong bends spoil many of the places, so the calmer ones count.
        return std::clamp(Ranked(wide, 0.25), noise_, 4.0 * noise_);
    };
    // On a figure or another part without any calm place, bends of the surface look like errors too. But those
    // get smaller quickly in a smaller place, and errors do not.
    std::size_t count = std::clamp<std::size_t>(points_.size() / 100, kAround, 900);
    scatter_ = spreadOver(count);
    while (count > kAround) {
        count = std::max<std::size_t>(kAround, 2 * count / 5);
        const double less = spreadOver(count);
        const auto beyond = [this](double spread) { return std::sqrt(std::max(0.0, spread * spread - noise_ * noise_)); };
        if (beyond(scatter_) < 2.0 * beyond(less) || beyond(scatter_) < 0.5 * noise_) {
            break;
        }
        scatter_ = less;
    }
    const double most = 2.0 * noise_ + 1.0e-5 * size_;
    for (auto& each : around_) {
        each.crease = each.crease || each.spread > most;
    }
}

} // namespace spark3d::scan
