#include "print_warping_parts.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

// The part as bricks, layer by layer.
namespace spark3d::simulation::warping {

namespace {

constexpr double kBricks = 4000.0;    // About how many a part gets
constexpr double kMostBricks = 20000.0;
constexpr int kSamples = 4;           // In a brick along each axis
constexpr int kMostSlices = 20;       // Layers of bricks are put down together above that
constexpr double kLeast = 0.1;        // A brick with less plastic than this share is left out

} // namespace

void Warping::Turn() {
    low_ = Vec3{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    Vec3 high = Times(low_, -1.0);
    points_.reserve(mesh_.nodes.size());
    for (const auto& p : mesh_.nodes) {
        points_.push_back({Dot(p, axes_[0]), Dot(p, axes_[1]), Dot(p, axes_[2])});
        const auto& q = points_.back();
        low_ = {std::min(low_.x, q.x), std::min(low_.y, q.y), std::min(low_.z, q.z)};
        high = {std::max(high.x, q.x), std::max(high.y, q.y), std::max(high.z, q.z)};
    }
    for (auto& p : points_) {
        p = Minus(p, low_);
    }
    extent_ = Values(Minus(high, low_));
    plastic_ = study_.printing;
    plastic_.up = {0.0, 0.0, 1.0}; // Everything here is along the axes of the print.
}

void Warping::ChooseSizes() {
    double volume = 0.0;
    for (const auto& e : mesh_.elements) {
        const auto p = [&](std::size_t i) { return points_[static_cast<std::size_t>(e[i])]; };
        volume += std::abs(Dot(Cross(Minus(p(1), p(0)), Minus(p(2), p(0))), Minus(p(3), p(0)))) / 6.0;
    }
    const double wanted = study_.elementSize > 0.0 ? study_.elementSize : std::min(std::cbrt(volume / kBricks), AutomaticElementSize(request_.shape));
    // A flat part still needs several slices, because the later ones bend the earlier ones.
    count_[2] = std::max(6, static_cast<int>(std::ceil(extent_[2] / wanted - 1.0e-6)));
    double beside = wanted;
    const double most = volume / (extent_[2] / count_[2]) / (beside * beside);
    if (study_.elementSize <= 0.0 && most > 2.0 * kBricks) {
        beside *= std::sqrt(most / (2.0 * kBricks));
    }
    for (;;) {
        count_[0] = std::max(1, static_cast<int>(std::ceil(extent_[0] / beside - 1.0e-6)));
        count_[1] = std::max(1, static_cast<int>(std::ceil(extent_[1] / beside - 1.0e-6)));
        for (std::size_t k = 0; k < 3; ++k) {
            size_[k] = extent_[k] / count_[k];
        }
        if (volume / (size_[0] * size_[1] * size_[2]) <= kMostBricks) {
            break;
        }
        beside *= 1.2;
        count_[2] = std::max(6, static_cast<int>(count_[2] / 1.2));
    }
}

std::vector<std::vector<Crossing>> Warping::CrossingsAlong(std::size_t axis) const {
    const std::size_t u = (axis + 1) % 3;
    const std::size_t v = (axis + 2) % 3;
    const int across = count_[u] * kSamples;
    const int up = count_[v] * kSamples;
    const double du = extent_[u] / across;
    const double dv = extent_[v] / up;
    // Lines a hair off the middle do not run along the edges of the triangles.
    const double shiftU = 0.5 + 1.37e-4;
    const double shiftV = 0.5 + 2.91e-4;
    std::vector<std::vector<Crossing>> out(static_cast<std::size_t>(across) * static_cast<std::size_t>(up));
    const auto one = [&](int a, int b, int c) {
        const auto p = Values(points_[static_cast<std::size_t>(a)]);
        const auto q = Values(points_[static_cast<std::size_t>(b)]);
        const auto r = Values(points_[static_cast<std::size_t>(c)]);
        const double area = (q[u] - p[u]) * (r[v] - p[v]) - (r[u] - p[u]) * (q[v] - p[v]);
        if (area == 0.0) {
            return;
        }
        const Vec3 normal = Unit(Cross(Minus(points_[static_cast<std::size_t>(b)], points_[static_cast<std::size_t>(a)]),
                                       Minus(points_[static_cast<std::size_t>(c)], points_[static_cast<std::size_t>(a)])));
        const double steep = std::abs(normal.z);
        const double wall = std::max(plastic_.topAndBottom * steep, plastic_.wall * std::sqrt(std::max(0.0, 1.0 - steep * steep)));
        const int u0 = std::max(0, static_cast<int>(std::floor(std::min({p[u], q[u], r[u]}) / du - shiftU)));
        const int u1 = std::min(across - 1, static_cast<int>(std::ceil(std::max({p[u], q[u], r[u]}) / du - shiftU)));
        const int v0 = std::max(0, static_cast<int>(std::floor(std::min({p[v], q[v], r[v]}) / dv - shiftV)));
        const int v1 = std::min(up - 1, static_cast<int>(std::ceil(std::max({p[v], q[v], r[v]}) / dv - shiftV)));
        for (int j = v0; j <= v1; ++j) {
            for (int i = u0; i <= u1; ++i) {
                const double x = (i + shiftU) * du;
                const double y = (j + shiftV) * dv;
                const double s = ((x - p[u]) * (r[v] - p[v]) - (r[u] - p[u]) * (y - p[v])) / area;
                const double t = ((q[u] - p[u]) * (y - p[v]) - (x - p[u]) * (q[v] - p[v])) / area;
                if (s >= 0.0 && t >= 0.0 && s + t <= 1.0) {
                    out[static_cast<std::size_t>(j) * static_cast<std::size_t>(across) + static_cast<std::size_t>(i)].push_back(
                        {p[axis] + s * (q[axis] - p[axis]) + t * (r[axis] - p[axis]), std::abs(Values(normal)[axis]), wall});
                }
            }
        }
    };
    for (const auto& face : mesh_.faces) {
        for (const auto& t : face.triangles) {
            one(t[0], t[3], t[5]);
            one(t[3], t[1], t[4]);
            one(t[5], t[4], t[2]);
            one(t[3], t[4], t[5]);
        }
    }
    for (auto& line : out) {
        std::sort(line.begin(), line.end(), [](const Crossing& a, const Crossing& b) { return a.at < b.at; });
    }
    return out;
}

void Warping::MakeBricks() {
    ChooseSizes();
    const std::array<std::vector<std::vector<Crossing>>, 3> lines{CrossingsAlong(0), CrossingsAlong(1), CrossingsAlong(2)};
    const auto total = static_cast<std::size_t>(count_[0]) * static_cast<std::size_t>(count_[1]) * static_cast<std::size_t>(count_[2]);
    std::vector<int> inside(total, 0);
    std::vector<int> walls(total, 0);
    const std::array<int, 3> fine{count_[0] * kSamples, count_[1] * kSamples, count_[2] * kSamples};
    for (int z = 0; z < fine[2]; ++z) {
        for (int y = 0; y < fine[1]; ++y) {
            for (int x = 0; x < fine[0]; ++x) {
                const std::array<int, 3> at{x, y, z};
                bool in = false;
                bool wall = false;
                for (std::size_t back = 3; back-- > 0;) { // Upward first, which decides what is inside
                    const std::size_t u = (back + 1) % 3;
                    const std::size_t v = (back + 2) % 3;
                    const auto& line = lines[back][static_cast<std::size_t>(at[v]) * static_cast<std::size_t>(fine[u]) + static_cast<std::size_t>(at[u])];
                    const double here = (at[back] + 0.5) * extent_[back] / fine[back];
                    std::size_t below = 0;
                    while (below < line.size() && line[below].at <= here) {
                        ++below;
                    }
                    if (back == 2) {
                        in = below % 2 == 1;
                        if (!in) {
                            break;
                        }
                    }
                    const auto near = [&](const Crossing& c) { return std::abs(c.at - here) * c.slant < c.wall; };
                    wall = wall || (below > 0 && near(line[below - 1])) || (below < line.size() && near(line[below]));
                }
                const std::size_t b = Index({x / kSamples, y / kSamples, z / kSamples});
                inside[b] += in ? 1 : 0;
                walls[b] += in && wall ? 1 : 0;
            }
        }
    }
    constexpr double kAll = kSamples * kSamples * kSamples;
    const int together = (count_[2] + kMostSlices - 1) / kMostSlices;
    slices_ = (count_[2] + together - 1) / together;
    std::vector<int> number(total, -1);
    for (int z = 0; z < count_[2]; ++z) {
        for (int y = 0; y < count_[1]; ++y) {
            for (int x = 0; x < count_[0]; ++x) {
                const std::size_t i = Index({x, y, z});
                if (inside[i] < kLeast * kAll) {
                    continue;
                }
                Brick b;
                b.place = {x, y, z};
                b.slice = z / together;
                b.full = inside[i] / kAll;
                b.solid = static_cast<double>(walls[i]) / inside[i];
                if (!plastic_.IsSolid()) {
                    const Vec3 p = Plus(low_, Vec3{(x + 0.5) * size_[0], (y + 0.5) * size_[1], (z + 0.5) * size_[2]});
                    const Vec3 model = Plus(Plus(Times(axes_[0], p.x), Times(axes_[1], p.y)), Times(axes_[2], p.z));
                    b.density = study_.printing.denser.DensityAt(model, study_.printing.infill);
                }
                number[i] = static_cast<int>(bricks_.size());
                bricks_.push_back(b);
            }
        }
    }
    WaitForTheBed(number);
    NumberNodes();
    ChooseMaterials();
}

std::size_t Warping::Index(const std::array<int, 3>& p) const {
    return (static_cast<std::size_t>(p[2]) * static_cast<std::size_t>(count_[1]) + static_cast<std::size_t>(p[1])) * static_cast<std::size_t>(count_[0]) +
           static_cast<std::size_t>(p[0]);
}

void Warping::NumberNodes() {
    const auto wide = static_cast<std::size_t>(count_[0] + 1);
    const auto deep = static_cast<std::size_t>(count_[1] + 1);
    grid_.assign(wide * deep * static_cast<std::size_t>(count_[2] + 1), -1);
    for (auto& b : bricks_) {
        for (std::size_t c = 0; c < 8; ++c) {
            const std::array<int, 3> p{b.place[0] + kCorner[c][0], b.place[1] + kCorner[c][1], b.place[2] + kCorner[c][2]};
            int& node = grid_[(static_cast<std::size_t>(p[2]) * deep + static_cast<std::size_t>(p[1])) * wide + static_cast<std::size_t>(p[0])];
            if (node < 0) {
                node = static_cast<int>(nodes_.size());
                nodes_.push_back({p[0] * size_[0], p[1] * size_[1], p[2] * size_[2]});
                share_.push_back(0.0);
                from_.push_back(b.slice);
                bed_.push_back(p[2] == 0 ? 0.0 : -1.0);
            }
            b.nodes[c] = node;
            const auto n = static_cast<std::size_t>(node);
            from_[n] = std::min(from_[n], b.slice);
            share_[n] += b.full;
            if (p[2] == 0) {
                bed_[n] += 0.25 * b.full * size_[0] * size_[1];
            }
        }
    }
    // The brick on the bed that is nearest to the middle always stays, so that the part cannot float.
    Vec3 middle{};
    double area = 0.0;
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        if (bed_[n] > 0.0) {
            middle = Plus(middle, Times(nodes_[n], bed_[n]));
            area += bed_[n];
        }
    }
    middle = Times(middle, 1.0 / area);
    double nearest = std::numeric_limits<double>::max();
    const Brick* chosen = nullptr;
    for (const auto& b : bricks_) {
        const Vec3 at = Plus(nodes_[static_cast<std::size_t>(b.nodes[0])], {0.5 * size_[0], 0.5 * size_[1], 0.0});
        if (b.place[2] == 0 && Length(Minus(at, middle)) < nearest) {
            nearest = Length(Minus(at, middle));
            chosen = &b;
        }
    }
    held_.assign(nodes_.size(), false);
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        held_[n] = bed_[n] > 0.0;
    }
    for (std::size_t c = 0; chosen && c < 4; ++c) {
        anchors_.push_back(static_cast<std::size_t>(chosen->nodes[c]));
    }
}

double Warping::Around(double z) const {
    const auto& heat = study_.printing.heat;
    return heat.air + (heat.bed - heat.air) * std::exp(-z / fade_);
}

const Brick* Warping::BrickNear(const std::array<double, 3>& p, const std::vector<int>& brickAt) const {
    std::array<int, 3> at{};
    for (std::size_t k = 0; k < 3; ++k) {
        at[k] = std::clamp(static_cast<int>(std::floor(p[k] / size_[k])), 0, count_[k] - 1);
    }
    const Brick* best = nullptr;
    double nearest = std::numeric_limits<double>::max();
    for (int reach = 0; reach <= 3 && !best; ++reach) {
        for (int z = std::max(0, at[2] - reach); z <= std::min(count_[2] - 1, at[2] + reach); ++z) {
            for (int y = std::max(0, at[1] - reach); y <= std::min(count_[1] - 1, at[1] + reach); ++y) {
                for (int x = std::max(0, at[0] - reach); x <= std::min(count_[0] - 1, at[0] + reach); ++x) {
                    const int b = brickAt[Index({x, y, z})];
                    const Vec3 away{p[0] - (x + 0.5) * size_[0], p[1] - (y + 0.5) * size_[1], p[2] - (z + 0.5) * size_[2]};
                    if (b >= 0 && Length(away) < nearest) {
                        nearest = Length(away);
                        best = &bricks_[static_cast<std::size_t>(b)];
                    }
                }
            }
        }
    }
    return best;
}

} // namespace spark3d::simulation::warping
