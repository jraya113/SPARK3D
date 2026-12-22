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
    drop(kept.masses);
    drop(kept.mounts);
    return kept;
}

double RocketDesign::BodyLength() const { return SectionStart(body.size()); }

double RocketDesign::MaxRadius() const {
    double radius = 0.0;
    for (const BodySection& s : body) {
        radius = std::max({radius, s.foreRadius, s.aftRadius});
    }
    return radius;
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
    for (const MassItem& m : masses) {
        if (!IsNotNegative(m.mass) || !IsNotNegative(m.length) || !IsNotNegative(m.radius)
            || !IsNotNegative(m.innerRadius) || !std::isfinite(m.position)) {
            problems.push_back("The item \"" + m.name + "\" has a value that can't be used.");
        }
    }
    return problems;
}

} // namespace spark3d::rocketry
