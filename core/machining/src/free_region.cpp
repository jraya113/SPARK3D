#include "free_region.hpp"

#include "in_parts.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace spark3d::machining {

FreeRegion::FreeRegion(const DropCutter& cutter, const kernel::BoundingBox& area, double step)
    : cutter_(cutter), grid_(GridOver(area, step, 1'500'000)) {
    tips_.resize(grid_.Count());
    ForEach(static_cast<std::size_t>(grid_.rows), [&](std::size_t row) {
        for (int column = 0; column < grid_.columns; ++column) {
            tips_[grid_.At(column, static_cast<int>(row))] = cutter_.TipAt(grid_.X(column), grid_.Y(static_cast<int>(row)));
        }
    });
}

kernel::Vec3 FreeRegion::Rim(kernel::Vec3 free, kernel::Vec3 blocked) const {
    while (std::hypot(blocked.x - free.x, blocked.y - free.y) > 0.001) {
        const kernel::Vec3 middle{(free.x + blocked.x) / 2.0, (free.y + blocked.y) / 2.0, free.z};
        (cutter_.TipAt(middle.x, middle.y) > free.z + kFine ? blocked : free) = middle;
    }
    return free;
}

bool FreeRegion::IsFree(const kernel::Vec3& a, const kernel::Vec3& b) const {
    const int count = static_cast<int>(std::ceil(std::hypot(b.x - a.x, b.y - a.y) / std::min(grid_.stepX, 0.2))) + 1;
    for (int i = 0; i <= count; ++i) {
        const double part = static_cast<double>(i) / count;
        const double height = a.z + (b.z - a.z) * part;
        if (cutter_.TipAt(a.x + (b.x - a.x) * part, a.y + (b.y - a.y) * part) > height + kFine) {
            return false;
        }
    }
    return true;
}

std::vector<kernel::Vec2> FreeRegion::StretchesAt(double height, double y, double left, double right) const {
    std::vector<kernel::Vec2> out;
    const int count = std::max(static_cast<int>(std::ceil((right - left) / grid_.stepX)), 1);
    const auto at = [&](int i) { return kernel::Vec3{left + (right - left) * i / count, y, height}; };
    const auto isFree = [&](const kernel::Vec3& p) { return cutter_.TipAt(p.x, p.y) <= height + kFine; };
    bool wasFree = false;
    for (int i = 0; i <= count; ++i) {
        const auto here = at(i);
        const bool free = isFree(here);
        if (free && !wasFree) {
            const double start = i == 0 ? left : Rim(here, at(i - 1)).x;
            out.push_back({start, start});
        } else if (!free && wasFree) {
            out.back().v = Rim(at(i - 1), here).x;
        }
        wasFree = free;
    }
    if (wasFree) {
        out.back().v = right;
    }
    return out;
}

/// Marching squares. Each line crosses the edges between a free place and one that is not.
std::vector<std::vector<kernel::Vec3>> FreeRegion::LinesAt(double height) const {
    // An edge has the number of its place, doubled, and one more when it goes to the back instead of to the right
    std::unordered_map<std::size_t, std::size_t> next;
    const auto edge = [&](int column, int row, bool back) { return grid_.At(column, row) * 2 + (back ? 1 : 0); };
    for (int row = 0; row + 1 < grid_.rows; ++row) {
        for (int column = 0; column + 1 < grid_.columns; ++column) {
            const std::array<bool, 4> blocked{
                IsBlocked(grid_.At(column, row), height), IsBlocked(grid_.At(column + 1, row), height),
                IsBlocked(grid_.At(column + 1, row + 1), height), IsBlocked(grid_.At(column, row + 1), height)};
            const std::array<std::size_t, 4> edges{edge(column, row, false), edge(column + 1, row, true),
                                                   edge(column, row + 1, false), edge(column, row, true)};
            // Around the square counter-clockwise: the line comes in where the part ends, and goes out where the next
            // stretch of the part begins. So the part is on the right.
            for (std::size_t i = 0; i < 4; ++i) {
                if (!blocked[i] || blocked[(i + 1) % 4]) {
                    continue;
                }
                std::size_t other = i;
                while (blocked[other]) { // Back to where this stretch of the part began
                    other = (other + 3) % 4;
                }
                next[edges[other]] = edges[i];
            }
        }
    }
    std::vector<std::vector<kernel::Vec3>> out;
    const auto point = [&](std::size_t number) {
        const auto place = number / 2;
        const int column = static_cast<int>(place % static_cast<std::size_t>(grid_.columns));
        const int row = static_cast<int>(place / static_cast<std::size_t>(grid_.columns));
        const bool back = number % 2 == 1;
        const kernel::Vec3 a{grid_.X(column), grid_.Y(row), height};
        const kernel::Vec3 b{grid_.X(column + (back ? 0 : 1)), grid_.Y(row + (back ? 1 : 0)), height};
        return IsBlocked(place, height) ? Rim(b, a) : Rim(a, b);
    };
    std::vector<std::size_t> starts;
    starts.reserve(next.size());
    for (const auto& [from, to] : next) {
        starts.push_back(from);
    }
    std::sort(starts.begin(), starts.end()); // The same way each time
    for (const auto start : starts) {
        std::vector<kernel::Vec3> line;
        for (auto at = next.find(start); at != next.end(); at = next.find(start)) {
            std::size_t here = start;
            while (true) {
                const auto step = next.find(here);
                if (step == next.end()) {
                    break;
                }
                line.push_back(point(here));
                here = step->second;
                next.erase(step);
            }
            line.push_back(point(here));
        }
        if (line.size() > 2) {
            out.push_back(std::move(line));
        }
    }
    return out;
}

} // namespace spark3d::machining
