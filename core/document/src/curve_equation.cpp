#include "spark3d/document/curve_equation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace spark3d::document {

namespace {

using kernel::Vec2;

constexpr std::size_t kFewest = 16; // Pieces of the spline
constexpr std::size_t kMost = 256;
constexpr double kCloseness = 1.0e-4; // Of the size of the curve
constexpr double kSmallest = 1.0e-3;

double ToSegment(const Vec2& a, const Vec2& b, const Vec2& at) {
    const Vec2 way{b.u - a.u, b.v - a.v};
    const double length = way.u * way.u + way.v * way.v;
    const double t = length > 0.0 ? std::clamp(((at.u - a.u) * way.u + (at.v - a.v) * way.v) / length, 0.0, 1.0) : 0.0;
    return std::hypot(at.u - a.u - t * way.u, at.v - a.v - t * way.v);
}

/// Every second place, which the spline goes through.
std::vector<Vec2> Half(const std::vector<Vec2>& places) {
    std::vector<Vec2> out;
    for (std::size_t i = 0; i < places.size(); i += 2) {
        out.push_back(places[i]);
    }
    return out;
}

/// How far the places between those that the spline goes through are from it.
double GapOf(const std::vector<Vec2>& places) {
    const int pieces = static_cast<int>(places.size() - 1) / 2;
    const auto drawn = kernel::SampleCurve({kernel::SketchCurveKind::Spline, Half(places), 0.0}, 8 * pieces);
    double gap = 0.0;
    for (std::size_t i = 1; i < places.size(); i += 2) {
        double nearest = std::numeric_limits<double>::max();
        for (std::size_t k = 1; k < drawn.size(); ++k) {
            nearest = std::min(nearest, ToSegment(drawn[k - 1], drawn[k], places[i]));
        }
        gap = std::max(gap, nearest);
    }
    return gap;
}

} // namespace

const char* VariableOf(const CurveEquation& equation) {
    return equation.kind == CurveEquation::Kind::Explicit ? "x" : "t";
}

kernel::Result<std::vector<Vec2>> PlacesOf(const CurveEquation& equation, const ParameterTable& parameters) {
    using Out = kernel::Result<std::vector<Vec2>>;
    const auto from = parameters.Evaluate(equation.from);
    const auto to = parameters.Evaluate(equation.to);
    if (!from || !to) {
        return Out::Failure(from ? to.error : from.error);
    }
    if (from.value == to.value) {
        return Out::Failure("The curve starts and ends at the same value");
    }
    for (std::size_t pieces = kFewest;; pieces *= 2) {
        std::vector<double> values;
        for (std::size_t i = 0; i <= 2 * pieces; ++i) {
            const double part = static_cast<double>(i) / static_cast<double>(2 * pieces);
            values.push_back(i == 2 * pieces ? to.value : from.value + part * (to.value - from.value));
        }
        auto first = equation.kind == CurveEquation::Kind::Explicit
                         ? kernel::Result<std::vector<double>>::Success(values)
                         : parameters.EvaluateOver(equation.first, VariableOf(equation), values);
        const auto second = parameters.EvaluateOver(equation.second, VariableOf(equation), values);
        if (!first || !second) {
            return Out::Failure(first ? second.error : first.error);
        }
        std::vector<Vec2> places;
        Vec2 low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        Vec2 high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
        for (std::size_t i = 0; i < values.size(); ++i) {
            Vec2 at{first.value[i], second.value[i]};
            if (equation.kind == CurveEquation::Kind::Polar) {
                const double angle = at.v * std::numbers::pi / 180.0;
                at = {at.u * std::cos(angle), at.u * std::sin(angle)};
            }
            low = {std::min(low.u, at.u), std::min(low.v, at.v)};
            high = {std::max(high.u, at.u), std::max(high.v, at.v)};
            places.push_back(at);
        }
        const double size = std::hypot(high.u - low.u, high.v - low.v);
        if (!(size > kSmallest) || size > 1.0e6) {
            return Out::Failure("The curve is too small or too large to draw");
        }
        if (pieces >= kMost || GapOf(places) < kCloseness * size) {
            return Out::Success(Half(places));
        }
    }
}

} // namespace spark3d::document
