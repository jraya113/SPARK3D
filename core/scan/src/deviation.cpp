#include "spark3d/scan/deviation.hpp"

#include "in_parts.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace spark3d::scan {

namespace {

constexpr double kFar = std::numeric_limits<double>::max();

struct Triangle {
    Vec3 a, b, c, normal;
};

/// The point of a triangle that is nearest to `p`.
Vec3 NearestOn(const Triangle& t, const Vec3& p) {
    const Vec3 ab = Minus(t.b, t.a), ac = Minus(t.c, t.a), ap = Minus(p, t.a);
    const double d1 = Dot(ab, ap), d2 = Dot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0) {
        return t.a;
    }
    const Vec3 bp = Minus(p, t.b);
    const double d3 = Dot(ab, bp), d4 = Dot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3) {
        return t.b;
    }
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
        return Add(t.a, ab, d1 / (d1 - d3));
    }
    const Vec3 cp = Minus(p, t.c);
    const double d5 = Dot(ab, cp), d6 = Dot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6) {
        return t.c;
    }
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
        return Add(t.a, ac, d2 / (d2 - d6));
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0) {
        return Add(t.b, Minus(t.c, t.b), (d4 - d3) / ((d4 - d3) + (d5 - d6)));
    }
    const double all = 1.0 / (va + vb + vc);
    return Add(Add(t.a, ab, vb * all), ac, vc * all);
}

double PartOf(const Vec3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

/// Finds the nearest triangle without looking at all of them.
class Tree {
public:
    explicit Tree(std::vector<Triangle> triangles) : triangles_(std::move(triangles)) { Build(0, triangles_.size()); }

    [[nodiscard]] double Distance(const Vec3& p, double limit) const {
        double nearest = limit * limit;
        double side = 0.0; // The largest wins at an edge or corner, where several triangles are equally near.
        double sign = 0.0;
        std::vector<std::size_t> open{0};
        while (!open.empty()) {
            const Node& node = nodes_[open.back()];
            open.pop_back();
            if (Away(node, p) > nearest * (1.0 + 1.0e-9)) {
                continue;
            }
            if (node.right != 0) {
                const bool leftFirst = Away(nodes_[node.left], p) < Away(nodes_[node.right], p);
                open.push_back(leftFirst ? node.right : node.left);
                open.push_back(leftFirst ? node.left : node.right);
                continue;
            }
            for (std::size_t i = node.first; i < node.last; ++i) {
                const Vec3 d = Minus(p, NearestOn(triangles_[i], p));
                const double square = Dot(d, d);
                if (square > nearest * (1.0 + 1.0e-9)) {
                    continue;
                }
                const double lean = Dot(d, triangles_[i].normal);
                if (square < nearest * (1.0 - 1.0e-9) || sign == 0.0 || std::abs(lean) > side) {
                    side = std::abs(lean);
                    sign = lean < 0.0 ? -1.0 : 1.0;
                }
                nearest = std::min(nearest, square);
            }
        }
        return sign == 0.0 ? std::numeric_limits<double>::quiet_NaN() : sign * std::sqrt(nearest);
    }

private:
    struct Node {
        Vec3 low{kFar, kFar, kFar};
        Vec3 high{-kFar, -kFar, -kFar};
        std::size_t left = 0;
        std::size_t right = 0; // 0 for a node without children
        std::size_t first = 0;
        std::size_t last = 0;
    };

    static double Away(const Node& node, const Vec3& p) {
        double sum = 0.0;
        for (int axis = 0; axis < 3; ++axis) {
            const double d = std::max({PartOf(node.low, axis) - PartOf(p, axis), PartOf(p, axis) - PartOf(node.high, axis), 0.0});
            sum += d * d;
        }
        return sum;
    }

    std::size_t Build(std::size_t first, std::size_t last) {
        const std::size_t index = nodes_.size();
        nodes_.emplace_back();
        Node node;
        node.first = first;
        node.last = last;
        for (std::size_t i = first; i < last; ++i) {
            for (const Vec3* p : {&triangles_[i].a, &triangles_[i].b, &triangles_[i].c}) {
                node.low = {std::min(node.low.x, p->x), std::min(node.low.y, p->y), std::min(node.low.z, p->z)};
                node.high = {std::max(node.high.x, p->x), std::max(node.high.y, p->y), std::max(node.high.z, p->z)};
            }
        }
        if (last - first > 4) {
            const Vec3 size = Minus(node.high, node.low);
            const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
            const std::size_t half = first + (last - first) / 2;
            const auto at = [this](std::size_t i) { return triangles_.begin() + static_cast<std::ptrdiff_t>(i); };
            const auto middle = [axis](const Triangle& t) { return PartOf(t.a, axis) + PartOf(t.b, axis) + PartOf(t.c, axis); };
            std::nth_element(at(first), at(half), at(last), [&](const Triangle& a, const Triangle& b) { return middle(a) < middle(b); });
            node.left = Build(first, half);
            node.right = Build(half, last);
        }
        nodes_[index] = node;
        return index;
    }

    std::vector<Triangle> triangles_;
    std::vector<Node> nodes_;
};

} // namespace

kernel::Result<std::vector<double>> DistancesTo(const std::vector<Vec3>& points, const kernel::Triangles& model, double limit) {
    using Out = kernel::Result<std::vector<double>>;
    std::vector<Triangle> triangles;
    triangles.reserve(model.corners.size());
    for (const auto& c : model.corners) {
        const Vec3 &a = model.points[c[0]], &b = model.points[c[1]], &d = model.points[c[2]];
        const Vec3 normal = Cross(Minus(b, a), Minus(d, a));
        if (Norm(normal) > 0.0) {
            triangles.push_back({a, b, d, Unit(normal)});
        }
    }
    if (triangles.empty()) {
        return Out::Failure("The model has no surface to compare with");
    }
    const Tree tree(std::move(triangles));
    std::vector<double> distances(points.size());
    InParts(points.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            distances[i] = tree.Distance(points[i], limit);
        }
    });
    return Out::Success(std::move(distances));
}

Deviation Summarize(const std::vector<double>& distances, double tolerance, double farthest) {
    Deviation out;
    double squares = 0.0;
    std::size_t good = 0;
    for (const double d : distances) {
        if (!(std::abs(d) <= farthest)) { // Also true for those that are not a number
            continue;
        }
        out.lowest = out.compared == 0 ? d : std::min(out.lowest, d);
        out.highest = out.compared == 0 ? d : std::max(out.highest, d);
        out.mean += d;
        squares += d * d;
        good += std::abs(d) <= tolerance ? 1 : 0;
        ++out.compared;
    }
    if (out.compared > 0) {
        const auto count = static_cast<double>(out.compared);
        out.mean /= count;
        out.usual = std::sqrt(squares / count);
        out.within = static_cast<double>(good) / count;
    }
    return out;
}

} // namespace spark3d::scan
