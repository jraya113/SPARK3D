#include "spark3d/kernel/sweep_law.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::kernel {

namespace {

constexpr std::size_t kMostRows = 200;

using Value = double LawPoint::*;

/// How fast a value changes at a row, so that the curve through the rows has no bumps.
double SlopeAt(const std::vector<LawPoint>& p, std::size_t i, Value value) {
    if (i == 0 || i + 1 == p.size()) {
        return 0.0;
    }
    const double before = p[i].at - p[i - 1].at;
    const double after = p[i + 1].at - p[i].at;
    const double in = (p[i].*value - p[i - 1].*value) / before;
    const double out = (p[i + 1].*value - p[i].*value) / after;
    if (in * out <= 0.0) {
        return 0.0;
    }
    const double a = 2.0 * after + before;
    const double b = after + 2.0 * before;
    return (a + b) / (a / in + b / out);
}

double Between(const std::vector<LawPoint>& p, std::size_t i, double at, bool straight, Value value) {
    const double step = p[i + 1].at - p[i].at;
    const double t = (at - p[i].at) / step;
    const double from = p[i].*value;
    const double to = p[i + 1].*value;
    if (straight) {
        return from + (to - from) * t;
    }
    const double u = 1.0 - t;
    return from * (1.0 + 2.0 * t) * u * u + to * (1.0 + 2.0 * u) * t * t +
           step * t * u * (SlopeAt(p, i, value) * u - SlopeAt(p, i + 1, value) * t);
}

} // namespace

std::string CheckLaw(const std::vector<LawPoint>& points) {
    if (points.size() > kMostRows) {
        return "The table has too many rows";
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& p = points[i];
        if (!(p.at >= 0.0 && p.at <= 1.0)) {
            return "The places in the table must lie between 0 and 100 %";
        }
        if (i > 0 && p.at - points[i - 1].at < 1.0e-3) {
            return "Each row of the table must lie further along the path than the one before";
        }
        if (!(p.scale >= 0.01 && p.scale <= 100.0)) {
            return "The size must lie between 1 and 10000 %";
        }
        if (!(std::abs(p.twistDegrees) <= 36000.0)) {
            return "The twist must be less than 100 turns";
        }
    }
    return {};
}

LawPoint LawAt(const SweepLaw& law, double at) {
    const auto& p = law.points;
    if (p.empty()) {
        return {at, 1.0, 0.0};
    }
    if (at <= p.front().at || at >= p.back().at) {
        LawPoint end = at <= p.front().at ? p.front() : p.back();
        end.at = at;
        return end;
    }
    std::size_t i = 0;
    while (i + 2 < p.size() && at > p[i + 1].at) {
        ++i;
    }
    return {at, Between(p, i, at, law.straight, &LawPoint::scale), Between(p, i, at, law.straight, &LawPoint::twistDegrees)};
}

} // namespace spark3d::kernel
