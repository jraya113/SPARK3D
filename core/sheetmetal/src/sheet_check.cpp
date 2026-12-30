#include "spark3d/sheetmetal/sheet_check.hpp"

#include "spark3d/kernel/sketch_profile.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace spark3d::sheetmetal {

namespace {

using kernel::Vec2;

constexpr double kTouches = 1.0e-3; // Ends that belong together, in mm
constexpr double kHemAngle = 170.0; // From here on, a bend folds the sheet back on itself

using Loop = std::vector<Vec2>;

double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

double DistanceToLine(const Vec2& p, const Vec2& from, const Vec2& to) {
    const Vec2 along{to.u - from.u, to.v - from.v};
    const double square = along.u * along.u + along.v * along.v;
    const double t = square > 0.0 ? std::clamp(((p.u - from.u) * along.u + (p.v - from.v) * along.v) / square, 0.0, 1.0) : 0.0;
    return Distance(p, {from.u + along.u * t, from.v + along.v * t});
}

double Width(const Loop& loop) {
    const auto [least, most] = std::minmax_element(loop.begin(), loop.end(), [](const Vec2& a, const Vec2& b) { return a.u < b.u; });
    return most->u - least->u;
}

/// The curves of the outline, joined end to end.
std::vector<Loop> LoopsOf(const std::vector<kernel::ProfileCurve>& outline) {
    std::vector<Loop> rest;
    for (const auto& curve : outline) {
        rest.push_back(kernel::SampleCurve(curve));
    }
    std::erase_if(rest, [](const Loop& points) { return points.empty(); });
    std::vector<Loop> loops;
    while (!rest.empty()) {
        Loop loop = std::move(rest.back());
        rest.pop_back();
        while (Distance(loop.front(), loop.back()) > kTouches) {
            const auto next = std::find_if(rest.begin(), rest.end(), [&loop](const Loop& points) {
                return Distance(points.front(), loop.back()) <= kTouches || Distance(points.back(), loop.back()) <= kTouches;
            });
            if (next == rest.end()) {
                break;
            }
            if (Distance(next->front(), loop.back()) > kTouches) {
                std::reverse(next->begin(), next->end());
            }
            loop.insert(loop.end(), next->begin(), next->end());
            rest.erase(next);
        }
        loops.push_back(std::move(loop));
    }
    return loops;
}

/// The point of the hole that is nearest to the bend. Points lie close together on arcs only, so
/// the ends of the bend are measured against the straight pieces too.
std::pair<double, Vec2> NearestTo(const FlatBend& bend, const Loop& hole) {
    std::pair<double, Vec2> nearest{std::numeric_limits<double>::max(), {}};
    const auto take = [&nearest](double distance, const Vec2& at) {
        if (distance < nearest.first) {
            nearest = {distance, at};
        }
    };
    for (const auto& [from, to] : bend.lines) {
        for (std::size_t i = 0; i < hole.size(); ++i) {
            const Vec2& a = hole[i];
            const Vec2& b = hole[(i + 1) % hole.size()];
            take(DistanceToLine(a, from, to), a);
            take(DistanceToLine(from, a, b), from);
            take(DistanceToLine(to, a, b), to);
        }
    }
    return nearest;
}

} // namespace

std::vector<SheetConcern> CheckFlatSheet(const FlatPattern& pattern) {
    auto holes = LoopsOf(pattern.outline);
    if (const auto border = std::max_element(holes.begin(), holes.end(), [](const Loop& a, const Loop& b) { return Width(a) < Width(b); });
        border != holes.end()) {
        holes.erase(border);
    }
    std::vector<SheetConcern> concerns;
    for (std::size_t i = 0; i < pattern.bends.size(); ++i) {
        const auto& bend = pattern.bends[i];
        const int number = static_cast<int>(i);
        if (bend.angleDeg < kHemAngle && bend.radiusMm < pattern.thicknessMm - kTouches) {
            const Vec2 at = bend.lines.empty() ? Vec2{} : bend.lines.front().first;
            concerns.push_back({SheetConcern::Kind::TightBend, number, bend.radiusMm, pattern.thicknessMm, at});
        }
        // Twice the thickness from where the bend ends is the usual rule.
        const double least = 0.5 * bend.bendAllowanceMm + 2.0 * pattern.thicknessMm;
        for (const auto& hole : holes) {
            if (const auto [distance, at] = NearestTo(bend, hole); distance < least - kTouches) {
                concerns.push_back({SheetConcern::Kind::HoleNearBend, number, distance, least, at});
            }
        }
    }
    return concerns;
}

} // namespace spark3d::sheetmetal
