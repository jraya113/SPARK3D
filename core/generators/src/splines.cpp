#include "spark3d/generators/splines.hpp"

#include "spark3d/generators/gears.hpp"
#include "spark3d/kernel/outline_solids.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace spark3d::generators {

namespace {

using kernel::ProfileCurve;
using kernel::Shape;
using kernel::SketchCurveKind;
using kernel::Vec2;
using Made = kernel::Result<Shape>;

constexpr double kPi = std::numbers::pi;

constexpr std::array kParallel{
    // Light series
    ParallelSpline{6, 23, 26, 6}, ParallelSpline{6, 26, 30, 6}, ParallelSpline{6, 28, 32, 7}, ParallelSpline{8, 32, 36, 6},
    ParallelSpline{8, 36, 40, 7}, ParallelSpline{8, 42, 46, 8}, ParallelSpline{8, 46, 50, 9}, ParallelSpline{8, 52, 58, 10},
    ParallelSpline{8, 56, 62, 10}, ParallelSpline{8, 62, 68, 12}, ParallelSpline{10, 72, 78, 12}, ParallelSpline{10, 82, 88, 12},
    ParallelSpline{10, 92, 98, 14}, ParallelSpline{10, 102, 108, 16}, ParallelSpline{10, 112, 120, 18},
    // Medium series
    ParallelSpline{6, 11, 14, 3}, ParallelSpline{6, 13, 16, 3.5}, ParallelSpline{6, 16, 20, 4}, ParallelSpline{6, 18, 22, 5},
    ParallelSpline{6, 21, 25, 5}, ParallelSpline{6, 23, 28, 6}, ParallelSpline{6, 26, 32, 6}, ParallelSpline{6, 28, 34, 7},
    ParallelSpline{8, 32, 38, 6}, ParallelSpline{8, 36, 42, 7}, ParallelSpline{8, 42, 48, 8}, ParallelSpline{8, 46, 54, 9},
    ParallelSpline{8, 52, 60, 10}, ParallelSpline{8, 56, 65, 10}, ParallelSpline{8, 62, 72, 12}, ParallelSpline{10, 72, 82, 12},
    ParallelSpline{10, 82, 92, 12}, ParallelSpline{10, 92, 102, 14}, ParallelSpline{10, 102, 112, 16}, ParallelSpline{10, 112, 125, 18},
};

std::string Short(double value) {
    std::string text = std::to_string(value);
    text.erase(text.find_last_not_of('0') + 1);
    if (text.back() == '.') {
        text.pop_back();
    }
    return text;
}

/// Teeth with straight, parallel sides between two circles.
std::vector<ProfileCurve> ParallelOutline(int count, double inner, double outer, double width) {
    std::vector<ProfileCurve> outline;
    const double r = 0.5 * inner;
    const double tip = 0.5 * outer;
    const double low = std::asin(0.5 * width / r);
    const double high = std::asin(0.5 * width / tip);
    const auto at = [](double radius, double angle) { return Vec2{radius * std::cos(angle), radius * std::sin(angle)}; };
    for (int i = 0; i < count; ++i) {
        const double middle = 2.0 * kPi * i / count;
        const double next = middle + 2.0 * kPi / count;
        outline.push_back({SketchCurveKind::Arc, {{0, 0}, at(tip, middle - high), at(tip, middle + high)}, 0.0});
        outline.push_back({SketchCurveKind::Line, {at(tip, middle + high), at(r, middle + low)}, 0.0});
        outline.push_back({SketchCurveKind::Arc, {{0, 0}, at(r, middle + low), at(r, next - low)}, 0.0});
        outline.push_back({SketchCurveKind::Line, {at(r, next - low), at(tip, next - high)}, 0.0});
    }
    return outline;
}

// Shares of the module, after ISO 4156 with a flat root
constexpr double kTooth = 0.5;     // Above the pitch circle, of the shaft
constexpr double kShaftRoot = 0.75;
constexpr double kHubRoot = 0.75;  // Above the pitch circle
constexpr double kHubTooth = 0.45; // Below it

Made Involute(const SplineSpec& s, bool hole, double length) {
    ToothSpec tooth;
    tooth.module = s.module;
    tooth.teeth = s.teeth;
    tooth.pressureAngle = 30.0;
    tooth.addendum = hole ? kHubRoot : kTooth;
    tooth.dedendum = hole ? kHubTooth : kShaftRoot;
    tooth.thinner = hole ? -s.play : 0.0;
    const auto outline = ToothOutline(tooth);
    return outline ? kernel::ExtrudeOutline(outline.value, length) : Made::Failure(outline.error);
}

} // namespace

std::string ParallelSpline::Name() const { return std::to_string(count) + " x " + Short(inner) + " x " + Short(outer); }

std::span<const ParallelSpline> ParallelSplines() { return kParallel; }

int NearestSpline(double diameter, bool shaft) {
    const auto gap = [&](const ParallelSpline& s) { return std::abs((shaft ? s.outer : s.inner) - diameter); };
    const auto best = std::min_element(kParallel.begin(), kParallel.end(), [&](const auto& a, const auto& b) { return gap(a) < gap(b); });
    return static_cast<int>(best - kParallel.begin());
}

kernel::Result<SplineFacts> DescribeSpline(const SplineSpec& s) {
    using Out = kernel::Result<SplineFacts>;
    if (s.play < 0.0 || s.play > 1.0) {
        return Out::Failure("The play must be from 0 to 1 mm");
    }
    if (s.kind == SplineKind::Parallel) {
        if (s.size < 0 || s.size >= static_cast<int>(kParallel.size())) {
            return Out::Failure("There is no standard spline of this size");
        }
        const auto& p = kParallel[static_cast<std::size_t>(s.size)];
        return Out::Success({p.outer, p.inner, p.outer + s.play, p.inner, p.count, 0.5 * (p.outer - p.inner)});
    }
    if (s.module < 0.25 || s.module > 20.0 || s.teeth < 6 || s.teeth > 100) {
        return Out::Failure("Involute splines have a module from 0.25 to 20 mm and 6 to 100 teeth");
    }
    const double pitch = s.module * s.teeth;
    return Out::Success({pitch + 2.0 * kTooth * s.module, pitch - 2.0 * kShaftRoot * s.module, pitch + 2.0 * kHubRoot * s.module,
                         pitch - 2.0 * kHubTooth * s.module, s.teeth, (kTooth + kHubTooth) * s.module});
}

kernel::Result<Shape> MakeSplineShaft(const SplineSpec& s, double length) {
    const auto facts = DescribeSpline(s);
    if (!facts) {
        return Made::Failure(facts.error);
    }
    if (s.kind == SplineKind::Involute) {
        return Involute(s, false, length);
    }
    const auto& p = kParallel[static_cast<std::size_t>(s.size)];
    return kernel::ExtrudeOutline(ParallelOutline(p.count, p.inner, p.outer, p.width), length);
}

kernel::Result<Shape> MakeSplineHole(const SplineSpec& s, double length) {
    const auto facts = DescribeSpline(s);
    if (!facts) {
        return Made::Failure(facts.error);
    }
    if (s.kind == SplineKind::Involute) {
        return Involute(s, true, length);
    }
    // The shaft is centered on its inner diameter, so the play is at the sides and outside.
    const auto& p = kParallel[static_cast<std::size_t>(s.size)];
    return kernel::ExtrudeOutline(ParallelOutline(p.count, p.inner, p.outer + s.play, p.width + s.play), length);
}

} // namespace spark3d::generators
