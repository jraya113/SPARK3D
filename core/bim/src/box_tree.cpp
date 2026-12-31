#include "box_tree.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace spark3d::bim {

namespace {

double Axis(const Vec3& p, int axis) {
    return axis == 0 ? p.x : axis == 1 ? p.y : p.z;
}

Aabb3 Around(const Aabb3& a, const Aabb3& b) {
    return {{std::min(a.min.x, b.min.x), std::min(a.min.y, b.min.y), std::min(a.min.z, b.min.z)}, {std::max(a.max.x, b.max.x), std::max(a.max.y, b.max.y), std::max(a.max.z, b.max.z)}};
}

} // namespace

std::optional<std::pair<double, double>> Inside(const Aabb3& box, const Vec3& start, const Vec3& way, double length) {
    double from = 0.0;
    double to = length;
    for (int axis = 0; axis < 3; ++axis) {
        const double step = Axis(way, axis);
        const double low = Axis(box.min, axis) - Axis(start, axis);
        const double high = Axis(box.max, axis) - Axis(start, axis);
        if (std::abs(step) < 1e-12) {
            if (low > 1e-9 || high < -1e-9) {
                return std::nullopt;
            }
            continue;
        }
        from = std::max(from, std::min(low / step, high / step));
        to = std::min(to, std::max(low / step, high / step));
    }
    return from <= to + 1e-9 ? std::optional(std::pair(from, to)) : std::nullopt;
}

BoxTree::BoxTree(const std::vector<Aabb3>& boxes) : order_(boxes.size()) {
    std::iota(order_.begin(), order_.end(), 0U);
    if (!boxes.empty()) {
        Split(boxes, 0, boxes.size());
    }
}

void BoxTree::Split(const std::vector<Aabb3>& boxes, std::size_t from, std::size_t to) {
    Aabb3 box = boxes[order_[from]];
    for (std::size_t i = from; i < to; ++i) {
        box = Around(box, boxes[order_[i]]);
    }
    const std::size_t own = nodes_.size();
    nodes_.push_back({box, from, to - from, 0});
    if (to - from > 4) {
        const int axis = box.SizeX() >= box.SizeY() && box.SizeX() >= box.SizeZ() ? 0 : box.SizeY() >= box.SizeZ() ? 1 : 2;
        const std::size_t middle = from + (to - from) / 2;
        const auto at = [&](std::size_t i) { return order_.begin() + static_cast<std::ptrdiff_t>(i); };
        std::nth_element(at(from), at(middle), at(to), [&](std::size_t a, std::size_t b) { return Axis(boxes[a].Center(), axis) < Axis(boxes[b].Center(), axis); });
        nodes_[own].count = 0;
        Split(boxes, from, middle);
        Split(boxes, middle, to);
    }
    nodes_[own].next = nodes_.size();
}

} // namespace spark3d::bim
