#include "part_window.hpp"

#include <algorithm>
#include <array>

namespace spark3d::viewport {

namespace {

struct Box {
    double left = 0.0;
    double top = 0.0;
    double right = 0.0;
    double bottom = 0.0;

    [[nodiscard]] bool Has(const ScreenPoint& p) const { return p.x >= left && p.x <= right && p.y >= top && p.y <= bottom; }
};

/// True when a piece of the line is in the box
bool Crosses(const Box& box, const ScreenPoint& a, const ScreenPoint& b) {
    double from = 0.0;
    double to = 1.0;
    const auto clip = [&](double start, double way, double low, double high) {
        if (way == 0.0) {
            return start >= low && start <= high;
        }
        const double one = (low - start) / way;
        const double other = (high - start) / way;
        from = std::max(from, std::min(one, other));
        to = std::min(to, std::max(one, other));
        return from <= to;
    };
    return clip(a.x, b.x - a.x, box.left, box.right) && clip(a.y, b.y - a.y, box.top, box.bottom);
}

bool Covers(const std::array<ScreenPoint, 3>& corners, const ScreenPoint& p) {
    int left = 0;
    int right = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto& a = corners[i];
        const auto& b = corners[(i + 1) % 3];
        const double side = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
        left += side > 0.0 ? 1 : 0;
        right += side < 0.0 ? 1 : 0;
    }
    return left == 0 || right == 0;
}

} // namespace

std::vector<std::string> PartsInWindow(const ColoredPartList& parts, const CameraState& camera, double width, double height, const PartWindow& window,
                                       const std::optional<kernel::Plane3>& section) {
    const Box box{std::min(window.from.x, window.to.x), std::min(window.from.y, window.to.y), std::max(window.from.x, window.to.x), std::max(window.from.y, window.to.y)};
    const auto isCutAway = [&](const std::array<float, 3>& p) {
        return section && (p[0] - section->origin.x) * section->normal.x + (p[1] - section->origin.y) * section->normal.y + (p[2] - section->origin.z) * section->normal.z > 0.0;
    };
    std::vector<std::string> out;
    std::vector<std::optional<ScreenPoint>> places;
    for (const auto& part : parts) {
        places.clear();
        std::size_t inside = 0;
        std::size_t shown = 0;
        for (const auto& point : part->points) {
            const bool isCut = isCutAway(point);
            places.push_back(isCut ? std::nullopt : ProjectToScreen(camera, width, height, {point[0], point[1], point[2]}));
            shown += isCut ? 0 : 1;
            inside += places.back() && box.Has(*places.back()) ? 1 : 0;
        }
        bool isIn = shown > 0 && (window.touching ? inside > 0 : inside == shown);
        for (std::size_t i = 0; window.touching && !isIn && i < part->triangles.size(); ++i) {
            const auto& [a, b, c] = part->triangles[i];
            if (places[a] && places[b] && places[c]) {
                const std::array corners{*places[a], *places[b], *places[c]};
                isIn = Crosses(box, corners[0], corners[1]) || Crosses(box, corners[1], corners[2]) || Crosses(box, corners[2], corners[0]) || Covers(corners, window.from);
            }
        }
        if (isIn) {
            out.push_back(part->id);
        }
    }
    return out;
}

} // namespace spark3d::viewport
