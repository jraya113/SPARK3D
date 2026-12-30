#include "drop_cutter.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace spark3d::machining {

namespace {

constexpr double kNone = -std::numeric_limits<double>::infinity();

kernel::Vec3 UpNormal(const std::array<kernel::Vec3, 3>& p) {
    const kernel::Vec3 u{p[1].x - p[0].x, p[1].y - p[0].y, p[1].z - p[0].z};
    const kernel::Vec3 v{p[2].x - p[0].x, p[2].y - p[0].y, p[2].z - p[0].z};
    kernel::Vec3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    const double length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    if (length < 1.0e-14 || std::abs(n.z) < 1.0e-7 * length) {
        return {};
    }
    const double scale = (n.z < 0.0 ? -1.0 : 1.0) / length;
    return {n.x * scale, n.y * scale, n.z * scale};
}

} // namespace

/// Keeping a distance is the same as a tool that is larger all around, by the round body of all points at that distance.
DropCutter::DropCutter(const kernel::Triangles& part, const Tool& tool, double allowance)
    : radius_(tool.Radius() + allowance), corner_(tool.CornerRadius() + allowance), allowance_(allowance) {
    Sort(part);
}

void DropCutter::Sort(const kernel::Triangles& part) {
    if (part.corners.empty()) {
        return;
    }
    double right = kNone;
    double back = kNone;
    left_ = front_ = -kNone;
    for (const auto& corners : part.corners) {
        Facet facet;
        for (std::size_t i = 0; i < 3; ++i) {
            const auto& p = facet.corners[i] = part.points[corners[i]];
            left_ = std::min(left_, p.x);
            front_ = std::min(front_, p.y);
            right = std::max(right, p.x);
            back = std::max(back, p.y);
        }
        facet.top = std::max({facet.corners[0].z, facet.corners[1].z, facet.corners[2].z});
        facet.normal = UpNormal(facet.corners);
        facets_.push_back(facet);
    }
    std::stable_sort(facets_.begin(), facets_.end(), [](const Facet& a, const Facet& b) { return a.top > b.top; });
    left_ -= radius_;
    front_ -= radius_;
    const double width = right + radius_ - left_;
    const double depth = back + radius_ - front_;
    tile_ = std::max({std::max(width, depth) / 400.0, radius_ / 4.0, 1.0e-3});
    columns_ = static_cast<int>(width / tile_) + 1;
    rows_ = static_cast<int>(depth / tile_) + 1;
    near_.resize(static_cast<std::size_t>(columns_) * static_cast<std::size_t>(rows_));
    const auto place = [&](double value, double start, int count) {
        return static_cast<int>(std::clamp((value - start) / tile_, 0.0, count - 1.0));
    };
    for (std::size_t i = 0; i < facets_.size(); ++i) {
        const auto& p = facets_[i].corners;
        const auto [x0, x1] = std::minmax({p[0].x, p[1].x, p[2].x});
        const auto [y0, y1] = std::minmax({p[0].y, p[1].y, p[2].y});
        for (int row = place(y0 - radius_, front_, rows_); row <= place(y1 + radius_, front_, rows_); ++row) {
            for (int column = place(x0 - radius_, left_, columns_); column <= place(x1 + radius_, left_, columns_); ++column) {
                near_[static_cast<std::size_t>(row * columns_ + column)].push_back(static_cast<std::uint32_t>(i));
            }
        }
    }
}

double DropCutter::Lift(double fromAxis) const {
    const double out = std::max(fromAxis - (radius_ - corner_), 0.0);
    return corner_ - std::sqrt(std::max(corner_ * corner_ - out * out, 0.0));
}

void DropCutter::DropOnFace(const Facet& facet, double x, double y, double& tip) const {
    const auto& n = facet.normal;
    if (n.z <= 0.0) {
        return;
    }
    // The place on the tool where its surface is parallel to the face
    const double flat = std::hypot(n.x, n.y);
    const double inner = flat > 1.0e-9 ? (radius_ - corner_) / flat : 0.0;
    const double cx = x - n.x * (inner + corner_);
    const double cy = y - n.y * (inner + corner_);
    const auto& p = facet.corners;
    bool hasLeft = false;
    bool hasRight = false;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto& a = p[i];
        const auto& b = p[(i + 1) % 3];
        const double side = (b.x - a.x) * (cy - a.y) - (b.y - a.y) * (cx - a.x);
        hasLeft = hasLeft || side > 0.0;
        hasRight = hasRight || side < 0.0;
    }
    if (hasLeft && hasRight) {
        return;
    }
    const double z = p[0].z - (n.x * (cx - p[0].x) + n.y * (cy - p[0].y)) / n.z;
    tip = std::max(tip, z - corner_ + corner_ * n.z);
}

void DropCutter::DropOnEdge(const kernel::Vec3& a, const kernel::Vec3& b, double x, double y, double& tip) const {
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    if (length < 1.0e-9) {
        const double away = std::hypot(x - a.x, y - a.y);
        if (away <= radius_) {
            tip = std::max(tip, std::max(a.z, b.z) - Lift(away));
        }
        return;
    }
    const double ux = (b.x - a.x) / length;
    const double uy = (b.y - a.y) / length;
    const double beside = (y - a.y) * ux - (x - a.x) * uy;
    const double foot = (x - a.x) * ux + (y - a.y) * uy;
    const double squared = radius_ * radius_ - beside * beside;
    if (squared < 0.0) {
        return;
    }
    const double half = std::sqrt(squared);
    double low = std::max(foot - half, 0.0);
    double high = std::min(foot + half, length);
    if (low > high) {
        return;
    }
    const double slope = (b.z - a.z) / length;
    const auto height = [&](double s) { return a.z + slope * s - Lift(std::hypot(beside, s - foot)); };
    double best = 0.0;
    if (slope == 0.0) {
        best = std::clamp(foot, low, high);
    } else if (corner_ <= 0.0) {
        best = slope > 0.0 ? high : low;
    } else if (corner_ >= radius_) {
        best = std::clamp(foot + slope * half / std::sqrt(1.0 + slope * slope), low, high);
    } else {
        for (int i = 0; i < 40; ++i) { // A single highest place
            const double s = low + (high - low) / 3.0;
            const double t = high - (high - low) / 3.0;
            if (height(s) >= height(t)) {
                high = t;
            } else {
                low = s;
            }
        }
        best = (low + high) / 2.0;
    }
    tip = std::max(tip, height(best));
}

double DropCutter::TipAt(double x, double y) const {
    const int column = static_cast<int>(std::floor((x - left_) / tile_));
    const int row = static_cast<int>(std::floor((y - front_) / tile_));
    if (column < 0 || row < 0 || column >= columns_ || row >= rows_) {
        return kNone;
    }
    double tip = kNone;
    for (const auto i : near_[static_cast<std::size_t>(row * columns_ + column)]) {
        const auto& facet = facets_[i];
        if (facet.top <= tip) {
            break;
        }
        DropOnFace(facet, x, y, tip);
        for (std::size_t corner = 0; corner < 3; ++corner) {
            DropOnEdge(facet.corners[corner], facet.corners[(corner + 1) % 3], x, y, tip);
        }
    }
    return tip + allowance_;
}

} // namespace spark3d::machining
