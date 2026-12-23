#include "spark3d/meshedit/distance_field.hpp"

#include "vectors.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

namespace spark3d::meshedit {
namespace {

constexpr int kLeaf = 6;
constexpr double kFar = 2.3; // So many radii away, a group of triangles counts as one

double Component(const Vec3& v, int axis) {
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}

Vec3 Lower(const Vec3& a, const Vec3& b) {
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
}
Vec3 Upper(const Vec3& a, const Vec3& b) {
    return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
}

double SquaredDistanceToBox(const Vec3& p, const Vec3& low, const Vec3& high) {
    const Vec3 nearest{std::clamp(p.x, low.x, high.x), std::clamp(p.y, low.y, high.y), std::clamp(p.z, low.z, high.z)};
    return Dot(p - nearest, p - nearest);
}

/// The point of a triangle that is nearest to `p`.
Vec3 NearestOnTriangle(const Vec3& p, const std::array<Vec3, 3>& t) {
    const Vec3 ab = t[1] - t[0], ac = t[2] - t[0], ap = p - t[0];
    const double d1 = Dot(ab, ap), d2 = Dot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0) {
        return t[0];
    }
    const Vec3 bp = p - t[1];
    const double d3 = Dot(ab, bp), d4 = Dot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3) {
        return t[1];
    }
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
        return d1 - d3 > 0.0 ? t[0] + ab * (d1 / (d1 - d3)) : t[0];
    }
    const Vec3 cp = p - t[2];
    const double d5 = Dot(ab, cp), d6 = Dot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6) {
        return t[2];
    }
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
        return d2 - d6 > 0.0 ? t[0] + ac * (d2 / (d2 - d6)) : t[0];
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0) {
        const double both = (d4 - d3) + (d5 - d6);
        return both > 0.0 ? t[1] + (t[2] - t[1]) * ((d4 - d3) / both) : t[1];
    }
    const double all = va + vb + vc;
    return all > 0.0 ? t[0] + ab * (vb / all) + ac * (vc / all) : t[0];
}

/// The part of the view all around `p` that a triangle covers, in steradians.
double SolidAngle(const Vec3& p, const std::array<Vec3, 3>& t) {
    const Vec3 a = t[0] - p, b = t[1] - p, c = t[2] - p;
    const double la = Length(a), lb = Length(b), lc = Length(c);
    const double above = Dot(a, Cross(b, c));
    const double below = la * lb * lc + Dot(a, b) * lc + Dot(b, c) * la + Dot(c, a) * lb;
    return 2.0 * std::atan2(above, below);
}

} // namespace

DistanceField::DistanceField(const kernel::Triangles& mesh) {
    triangles_.reserve(mesh.corners.size());
    for (const auto& c : mesh.corners) {
        triangles_.push_back({mesh.points[c[0]], mesh.points[c[1]], mesh.points[c[2]]});
        const auto& t = triangles_.back();
        centers_.push_back((t[0] + t[1] + t[2]) * (1.0 / 3.0));
    }
    order_.resize(triangles_.size());
    std::iota(order_.begin(), order_.end(), 0);
    if (!order_.empty()) {
        nodes_.reserve(triangles_.size());
        Build(0, static_cast<int>(order_.size()));
        low_ = nodes_.front().low;
        high_ = nodes_.front().high;
    }
}

int DistanceField::Build(int first, int count) {
    constexpr double kInf = std::numeric_limits<double>::max();
    Node node;
    node.low = {kInf, kInf, kInf};
    node.high = {-kInf, -kInf, -kInf};
    double area = 0.0;
    Vec3 middle{};
    for (int i = first; i < first + count; ++i) {
        const auto index = static_cast<std::size_t>(order_[static_cast<std::size_t>(i)]);
        const auto& t = triangles_[index];
        for (const auto& corner : t) {
            node.low = Lower(node.low, corner);
            node.high = Upper(node.high, corner);
        }
        const Vec3 vector = AreaVector(t[0], t[1], t[2]);
        const double size = Length(vector);
        node.dipole = node.dipole + vector;
        node.center = node.center + centers_[index] * size;
        middle = middle + centers_[index];
        area += size;
    }
    node.center = area > 0.0 ? node.center * (1.0 / area) : middle * (1.0 / count);
    for (int i = first; i < first + count; ++i) {
        for (const auto& corner : triangles_[static_cast<std::size_t>(order_[static_cast<std::size_t>(i)])]) {
            node.reach = std::max(node.reach, Distance(node.center, corner));
        }
    }
    node.first = first;
    node.count = count;
    const int index = static_cast<int>(nodes_.size());
    nodes_.push_back(node);
    if (count <= kLeaf) {
        return index;
    }
    const Vec3 size = node.high - node.low;
    const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
    const int half = count / 2;
    std::nth_element(order_.begin() + first, order_.begin() + first + half, order_.begin() + first + count,
                     [&](int a, int b) {
                         return Component(centers_[static_cast<std::size_t>(a)], axis) <
                                Component(centers_[static_cast<std::size_t>(b)], axis);
                     });
    const int left = Build(first, half);
    const int right = Build(first + half, count - half);
    nodes_[static_cast<std::size_t>(index)].left = left;
    nodes_[static_cast<std::size_t>(index)].right = right;
    return index;
}

DistanceField::Nearest DistanceField::NearestTo(const Vec3& p, double within) const {
    Nearest best;
    double least = within < 1.0e150 ? within * within : std::numeric_limits<double>::max();
    // Halves are as large as each other, so the tree is never deeper than this.
    std::array<int, 64> open{};
    std::size_t waiting = 0;
    if (!nodes_.empty()) {
        open[waiting++] = 0;
    }
    while (waiting > 0) {
        const Node& node = nodes_[static_cast<std::size_t>(open[--waiting])];
        if (SquaredDistanceToBox(p, node.low, node.high) >= least) {
            continue;
        }
        if (node.left < 0) {
            for (int i = node.first; i < node.first + node.count; ++i) {
                const auto index = static_cast<std::size_t>(order_[static_cast<std::size_t>(i)]);
                const Vec3 point = NearestOnTriangle(p, triangles_[index]);
                const double distance = Dot(point - p, point - p);
                if (distance < least) {
                    least = distance;
                    best.point = point;
                    best.triangle = index;
                }
            }
            continue;
        }
        const Node& left = nodes_[static_cast<std::size_t>(node.left)];
        const Node& right = nodes_[static_cast<std::size_t>(node.right)];
        const bool leftFirst =
            SquaredDistanceToBox(p, left.low, left.high) <= SquaredDistanceToBox(p, right.low, right.high);
        open[waiting++] = leftFirst ? node.right : node.left;
        open[waiting++] = leftFirst ? node.left : node.right;
    }
    best.distance = std::sqrt(least);
    return best;
}

double DistanceField::Winding(const Vec3& p) const {
    double angle = 0.0;
    std::array<int, 64> open{};
    std::size_t waiting = 0;
    if (!nodes_.empty()) {
        open[waiting++] = 0;
    }
    while (waiting > 0) {
        const Node& node = nodes_[static_cast<std::size_t>(open[--waiting])];
        const Vec3 away = node.center - p;
        const double distance = Length(away);
        if (distance > kFar * node.reach) {
            angle += Dot(node.dipole, away) / (distance * distance * distance);
        } else if (node.left < 0) {
            for (int i = node.first; i < node.first + node.count; ++i) {
                angle += SolidAngle(p, triangles_[static_cast<std::size_t>(order_[static_cast<std::size_t>(i)])]);
            }
        } else {
            open[waiting++] = node.left;
            open[waiting++] = node.right;
        }
    }
    return angle / (4.0 * std::numbers::pi);
}

double DistanceField::Depth(const Vec3& p) const {
    const double distance = NearestTo(p).distance;
    return Winding(p) > 0.5 ? distance : -distance;
}

} // namespace spark3d::meshedit
