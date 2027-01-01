#include "spark3d/rocketry/rocket_design.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::rocketry {

namespace {

/// Radius of a nose of the given length and base radius, at `x` from its tip.
double NoseRadius(NoseShape shape, double parameter, double x, double radius, double length) {
    const double t = std::clamp(x / length, 0.0, 1.0);
    switch (shape) {
    case NoseShape::Conical:
        break;
    case NoseShape::Ogive: {
        if (parameter < 0.001) {
            break;
        }
        // An ogive shorter than its radius does not exist, so a half sphere is squeezed instead.
        const double l = std::max(length, radius);
        const double at = t * l;
        const double r = std::sqrt((l * l + radius * radius)
                                   * (std::pow((2.0 - parameter) * l, 2) + std::pow(parameter * radius, 2))
                                   / (4.0 * std::pow(parameter * radius, 2)));
        const double center = l / parameter;
        const double base = std::sqrt(std::max(r * r - center * center, 0.0));
        return std::sqrt(std::max(r * r - (center - at) * (center - at), 0.0)) - base;
    }
    case NoseShape::Ellipsoid:
        return radius * std::sqrt(t * (2.0 - t));
    case NoseShape::PowerSeries:
        return radius * std::pow(t, parameter);
    case NoseShape::ParabolicSeries:
        return radius * t * (2.0 - parameter * t) / (2.0 - parameter);
    case NoseShape::HaackSeries: {
        const double theta = std::acos(1.0 - 2.0 * t);
        return radius
               * std::sqrt(std::max(theta - std::sin(2.0 * theta) / 2.0
                                        + parameter * std::pow(std::sin(theta), 3), 0.0)
                           / std::numbers::pi);
    }
    }
    return radius * t;
}

bool IsPositive(double value) { return std::isfinite(value) && value > 0.0; }
bool IsNotNegative(double value) { return std::isfinite(value) && value >= 0.0; }

double MaxParameter(NoseShape shape) {
    return shape == NoseShape::HaackSeries ? 1.0 / 3.0 + 1e-9 : 1.0;
}

} // namespace

double BodySection::RadiusAt(double x) const {
    if (length <= 0.0 || foreRadius == aftRadius) {
        return aftRadius;
    }
    const double at = std::clamp(x, 0.0, length);
    if (aftRadius > foreRadius) {
        return foreRadius + NoseRadius(shape, shapeParameter, at, aftRadius - foreRadius, length);
    }
    return aftRadius + NoseRadius(shape, shapeParameter, length - at, foreRadius - aftRadius, length);
}

double FinSet::RootChord() const { return outline.empty() ? 0.0 : outline.back().x - outline.front().x; }

double FinSet::Span() const {
    double span = 0.0;
    for (const FinPoint& p : outline) {
        span = std::max(span, p.y);
    }
    return span;
}

std::vector<FinPoint> TrapezoidalFin(double rootChord, double tipChord, double sweepLength, double span) {
    return {{0.0, 0.0}, {sweepLength, span}, {sweepLength + tipChord, span}, {rootChord, 0.0}};
}

std::vector<FinPoint> EllipticalFin(double rootChord, double span) {
    constexpr int kSegments = 180;
    std::vector<FinPoint> points;
    points.reserve(kSegments + 1);
    for (int i = 0; i <= kSegments; ++i) {
        const double angle = std::numbers::pi * i / kSegments;
        points.push_back({rootChord / 2.0 * (1.0 - std::cos(angle)), span * std::sin(angle)});
    }
    points.back() = {rootChord, 0.0};
    return points;
}

std::string OutlineProblem(const std::vector<FinPoint>& outline) {
    constexpr double kClose = 1.0e-6;
    const std::size_t count = outline.size();
    if (count < 3) {
        return "The outline of the fins needs at least three corners";
    }
    if (count > kMostFinCorners) {
        return "The outline of the fins can have up to " + std::to_string(kMostFinCorners) + " corners";
    }
    if (!std::ranges::all_of(outline, [](const FinPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); })) {
        return "A corner of the fins has a value that can't be used";
    }
    if (std::abs(outline.front().y) > kClose || std::abs(outline.back().y) > kClose) {
        return "The first and the last corner of the fins must lie on the tube";
    }
    if (outline.back().x - outline.front().x <= kClose) {
        return "The last corner of the fins must lie behind the first one";
    }
    for (std::size_t i = 1; i + 1 < count; ++i) {
        if (outline[i].y <= kClose) {
            return "Corner " + std::to_string(i + 1) + " of the fins must lie outside the tube";
        }
    }
    // Positive when c lies to the left of the line from a to b.
    const auto side = [](const FinPoint& a, const FinPoint& b, const FinPoint& c) {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    };
    const auto isBetween = [](const FinPoint& a, const FinPoint& b, const FinPoint& p) {
        return p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x) && p.y >= std::min(a.y, b.y) && p.y <= std::max(a.y, b.y);
    };
    // The edges, with the root as the last one
    for (std::size_t i = 0; i < count; ++i) {
        const FinPoint& a = outline[i];
        const FinPoint& b = outline[(i + 1) % count];
        const FinPoint& next = outline[(i + 2) % count];
        if (std::hypot(b.x - a.x, b.y - a.y) <= kClose) {
            return "Two corners of the fins lie in the same place";
        }
        const double back = (b.x - a.x) * (next.x - b.x) + (b.y - a.y) * (next.y - b.y);
        if (back < 0.0 && std::abs(side(a, b, next)) <= 1.0e-9 * -back) {
            return "An edge of the fins runs back over the one before";
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        const FinPoint& a = outline[i];
        const FinPoint& b = outline[(i + 1) % count];
        for (std::size_t k = i + 2; k < count; ++k) {
            if (i == 0 && k + 1 == count) {
                continue; // They share the first corner.
            }
            const FinPoint& c = outline[k];
            const FinPoint& d = outline[(k + 1) % count];
            const double c1 = side(a, b, c);
            const double d1 = side(a, b, d);
            const double a1 = side(c, d, a);
            const double b1 = side(c, d, b);
            const bool cross = (c1 > 0.0) != (d1 > 0.0) && (a1 > 0.0) != (b1 > 0.0) && c1 != d1 && a1 != b1;
            const bool touch = (c1 == 0.0 && isBetween(a, b, c)) || (d1 == 0.0 && isBetween(a, b, d))
                               || (a1 == 0.0 && isBetween(c, d, a)) || (b1 == 0.0 && isBetween(c, d, b));
            if (cross || touch) {
                return "The edges of the fins cross each other";
            }
        }
    }
    return {};
}

int RocketDesign::StageCount() const {
    int last = 0;
    for (const BodySection& s : body) {
        last = std::max(last, s.stage);
    }
    return last + 1;
}

MotorMount RocketDesign::MountOf(int stage) const {
    const auto it = std::ranges::find(mounts, stage, &MotorMount::stage);
    return it == mounts.end() ? MotorMount{0.0, 0.0, 1, stage} : *it;
}

RocketDesign RocketDesign::UpTo(int stage) const {
    RocketDesign kept = *this;
    const auto drop = [&](auto& parts) { std::erase_if(parts, [&](const auto& part) { return part.stage > stage; }); };
    drop(kept.body);
    drop(kept.fins);
    drop(kept.lugs);
    drop(kept.buttons);
    drop(kept.masses);
    drop(kept.mounts);
    drop(kept.sides);
    return kept;
}

double RocketDesign::BodyLength() const { return SectionStart(body.size()); }

double RocketDesign::MaxRadius() const {
    double radius = 0.0;
    for (const BodySection& s : body) {
        radius = std::max({radius, s.foreRadius, s.aftRadius});
    }
    for (const SideGroup& side : sides) {
        radius = std::max(radius, side.design.MaxRadius());
    }
    return radius;
}

double RocketDesign::Tail() const {
    double tail = BodyLength();
    for (const SideGroup& side : sides) {
        tail = std::max(tail, side.position + side.design.BodyLength());
    }
    return tail;
}

double RocketDesign::SectionStart(std::size_t index) const {
    double start = 0.0;
    for (std::size_t i = 0; i < std::min(index, body.size()); ++i) {
        start += body[i].length;
    }
    return start;
}

double RocketDesign::RadiusAt(double position) const {
    double start = 0.0;
    for (const BodySection& s : body) {
        if (position >= start && position <= start + s.length) {
            return s.RadiusAt(position - start);
        }
        start += s.length;
    }
    return 0.0;
}

std::vector<std::string> RocketDesign::Problems() const {
    std::vector<std::string> problems;
    if (body.empty() || !(MaxRadius() > 0.0)) {
        problems.emplace_back("The rocket needs at least one body piece.");
        return problems;
    }
    for (const BodySection& s : body) {
        if (!IsPositive(s.length) || !IsNotNegative(s.foreRadius) || !IsNotNegative(s.aftRadius)
            || !IsNotNegative(s.wallThickness) || !IsNotNegative(s.density)
            || (s.foreRadius == 0.0 && s.aftRadius == 0.0)) {
            problems.push_back("The body piece \"" + s.name + "\" has a size that can't be used.");
        } else if (!(s.shapeParameter >= 0.0 && s.shapeParameter <= MaxParameter(s.shape))
                   && s.foreRadius != s.aftRadius) {
            problems.push_back("The shape parameter of \"" + s.name + "\" is out of range.");
        }
    }
    // The pieces of a stage lie together, and the stages follow each other.
    for (std::size_t i = 0; i < body.size(); ++i) {
        const int before = i == 0 ? 0 : body[i - 1].stage;
        if (body[i].stage != before && (i == 0 || body[i].stage != before + 1)) {
            problems.push_back("The body piece \"" + body[i].name + "\" is in the wrong stage.");
        }
    }
    for (const MotorMount& m : mounts) {
        if (m.count < 1 || !IsNotNegative(m.diameter) || !IsNotNegative(m.aftPosition)
            || std::ranges::count(mounts, m.stage, &MotorMount::stage) > 1) {
            problems.emplace_back("A motor mount has a value that can't be used.");
        }
    }
    if (!IsPositive(surfaceRoughness)) {
        problems.emplace_back("The surface roughness must be more than zero.");
    }
    const double length = BodyLength();
    for (const FinSet& f : fins) {
        const bool closed = f.outline.size() >= 3 && f.outline.front().x == 0.0 && f.outline.front().y == 0.0
                            && f.outline.back().y == 0.0;
        const bool above = std::all_of(f.outline.begin(), f.outline.end(), [](const FinPoint& p) {
            return std::isfinite(p.x) && IsNotNegative(p.y);
        });
        if (f.count < 1 || !closed || !above || !IsPositive(f.RootChord()) || !IsPositive(f.Span())
            || !IsPositive(f.thickness) || !IsNotNegative(f.density)) {
            problems.push_back("The fins \"" + f.name + "\" have a size that can't be used.");
        } else if (!(f.position >= 0.0 && f.position + f.RootChord() <= length + 1e-6)) {
            problems.push_back("The fins \"" + f.name + "\" reach past the end of the body.");
        }
    }
    for (const LaunchLug& l : lugs) {
        if (!IsPositive(l.length) || !IsPositive(l.outerRadius) || !IsNotNegative(l.innerRadius)
            || l.innerRadius >= l.outerRadius || !IsNotNegative(l.density) || !IsNotNegative(l.position)) {
            problems.emplace_back("A launch lug has a size that can't be used.");
        }
    }
    for (const RailButton& b : buttons) {
        if (!IsPositive(b.height) || !IsPositive(b.innerRadius) || b.innerRadius > b.outerRadius || !IsNotNegative(b.baseThickness) || !IsNotNegative(b.rimThickness) || b.baseThickness + b.rimThickness > b.height || !IsNotNegative(b.density) || !IsNotNegative(b.position)) {
            problems.emplace_back("A rail button has a size that can't be used.");
        }
    }
    for (const MassItem& m : masses) {
        if (!IsNotNegative(m.mass) || !IsNotNegative(m.length) || !IsNotNegative(m.radius)
            || !IsNotNegative(m.innerRadius) || !std::isfinite(m.position)) {
            problems.push_back("The item \"" + m.name + "\" has a value that can't be used.");
        }
    }
    for (const SideGroup& s : sides) {
        if (s.count < 2 || !IsNotNegative(s.position) || !IsPositive(s.distance) || !std::isfinite(s.turn) || s.stage < 0
            || s.stage >= StageCount() || s.design.StageCount() > 1 || !s.design.sides.empty()) {
            problems.push_back("The side boosters \"" + s.name + "\" have a value that can't be used.");
        }
        for (const std::string& problem : s.design.Problems()) {
            problems.push_back(s.name + ": " + problem);
        }
    }
    return problems;
}

} // namespace spark3d::rocketry
