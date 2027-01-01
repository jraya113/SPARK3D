#include "sketch_geometry.hpp"
#include "sketch_shape_parts.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

// Which clicks and sizes each shape asks for.
namespace spark3d::sketch::shapes {

namespace {

double SignOf(double value) {
    return value < 0.0 ? -1.0 : 1.0;
}

/// How the next click is measured.
enum class Measure {
    Place,     // Where it is
    None,
    Polar,     // Length and direction from the click before
    Across,    // Only the length
    Box,       // Width and height from the click before
    Beside,    // Distance from the line through the two clicks before
    Bulge,     // Radius of the arc from the first to the second click
    Turn,      // Angle around the first click
    BesideArc, // Distance from the center arc of a slot
};

struct Step {
    Measure measure = Measure::None;
    double factor = 1.0; // From the distance of the click to the size that is shown
    const char* first = "";
    const char* second = "";
};

Step StepOf(Shape shape, std::size_t click) {
    constexpr const char* kLength = "Length";
    constexpr const char* kAngle = "Angle";
    constexpr const char* kWidth = "Width";
    constexpr const char* kDiameter = "Diameter";
    constexpr const char* kRadius = "Radius";
    const Step polar{Measure::Polar, 1.0, kLength, kAngle};
    const Step beside{Measure::Beside, 2.0, kWidth};
    if (click == 0) {
        return shape == Shape::CircleTangent || shape == Shape::ArcTangent ? Step{} : Step{Measure::Place, 1.0, "X", "Y"};
    }
    switch (shape) {
    case Shape::Line: return polar;
    case Shape::CircleCenter: return {Measure::Across, 2.0, kDiameter};
    case Shape::CircleTwoPoint: return {Measure::Across, 1.0, kDiameter};
    case Shape::Ellipse: return click == 1 ? polar : Step{Measure::Beside, 1.0, kWidth};
    case Shape::ArcThreePoint: return click == 1 ? polar : Step{Measure::Bulge, 1.0, kRadius};
    case Shape::ArcCenter: return click == 1 ? Step{Measure::Polar, 1.0, kRadius, kAngle} : Step{Measure::Turn, 1.0, kAngle};
    case Shape::RectTwoPoint: return {Measure::Box, 1.0, kWidth, "Height"};
    case Shape::RectCenter: return {Measure::Box, 2.0, kWidth, "Height"};
    case Shape::RectThreePoint: return click == 1 ? polar : Step{Measure::Beside, 1.0, kWidth};
    case Shape::RectThreePointCenter: return click == 1 ? Step{Measure::Polar, 2.0, kLength, kAngle} : beside;
    case Shape::SlotCenters:
    case Shape::SlotOverall:
    case Shape::SlotCenterPoint: return click == 1 ? polar : beside;
    case Shape::SlotThreePointArc:
        return click == 1 ? polar : click == 2 ? Step{Measure::Bulge, 1.0, kRadius}
                                               : Step{Measure::BesideArc, 2.0, kWidth};
    case Shape::SlotCenterArc:
        return click == 1   ? Step{Measure::Polar, 1.0, kRadius, kAngle}
               : click == 2 ? Step{Measure::Turn, 1.0, kAngle}
                            : Step{Measure::BesideArc, 2.0, kWidth};
    case Shape::Polygon: return {Measure::Polar, 2.0, kDiameter, kAngle};
    case Shape::CircleThreePoint:
    case Shape::CircleTangent:
    case Shape::ArcTangent: break;
    }
    return {};
}

} // namespace

std::optional<std::pair<Vec2, double>> CenterArcOf(Shape shape, const std::vector<Vec2>& clicks) {
    if (shape == Shape::SlotCenterArc) {
        return std::pair(clicks[0], Distance(clicks[0], clicks[1]));
    }
    const auto center = CenterThrough(clicks[0], clicks[2], clicks[1]);
    return center ? std::optional(std::pair(*center, Distance(*center, clicks[0]))) : std::nullopt;
}

} // namespace spark3d::sketch::shapes

namespace spark3d::sketch {

using namespace shapes;

std::optional<Vec2> DirectionBeyond(const document::SketchData& sketch, int point) {
    const auto* curve = EndingAt(sketch, point);
    if (!curve) {
        return std::nullopt;
    }
    const auto points = document::GeometryOf(sketch, *curve).points;
    if (curve->kind == SketchCurveKind::Line) {
        return Unit(curve->points[1] == point ? Minus(points[1], points[0]) : Minus(points[0], points[1]));
    }
    const bool atEnd = curve->points[2] == point;
    const Vec2 forward = Left(Unit(Minus(points[atEnd ? 2 : 1], points[0])));
    return atEnd ? forward : Vec2{-forward.u, -forward.v};
}

std::size_t ClicksOf(Shape shape) {
    switch (shape) {
    case Shape::Line:
    case Shape::CircleCenter:
    case Shape::CircleTwoPoint:
    case Shape::ArcTangent:
    case Shape::RectTwoPoint:
    case Shape::RectCenter:
    case Shape::Polygon: return 2;
    case Shape::SlotThreePointArc:
    case Shape::SlotCenterArc: return 4;
    default: return 3;
    }
}

std::vector<ShapeSize> SizesOf(Shape shape, const std::vector<Vec2>& clicks, const Vec2& at) {
    const Step step = StepOf(shape, clicks.size());
    const auto length = [&](double value) { return ShapeSize{step.first, false, step.factor * value}; };
    switch (step.measure) {
    case Measure::None: break;
    case Measure::Place: return {{step.first, false, at.u}, {step.second, false, at.v}};
    case Measure::Polar:
        return {length(Distance(clicks.back(), at)), {step.second, true, AngleOf(Minus(at, clicks.back()))}};
    case Measure::Across: return {length(Distance(clicks.back(), at))};
    case Measure::Box:
        return {length(std::abs(at.u - clicks.back().u)),
                {step.second, false, step.factor * std::abs(at.v - clicks.back().v)}};
    case Measure::Beside:
        return {length(std::abs(Dot(Minus(at, clicks[0]), Left(Unit(Minus(clicks[1], clicks[0]))))))};
    case Measure::Bulge: {
        const auto center = CenterThrough(clicks[0], at, clicks[1]);
        return {length(center ? Distance(*center, clicks[0]) : 0.0)};
    }
    case Measure::Turn:
        return {{step.first, true, std::abs(TurnBetween(Minus(clicks[1], clicks[0]), Minus(at, clicks[0])))}};
    case Measure::BesideArc: {
        const auto arc = CenterArcOf(shape, clicks);
        return {length(arc ? std::abs(Distance(at, arc->first) - arc->second) : 0.0)};
    }
    }
    return {};
}

std::optional<Vec2> PlaceOf(Shape shape, const std::vector<Vec2>& clicks, const Vec2& at,
                            const std::vector<std::optional<double>>& typed) {
    const Step step = StepOf(shape, clicks.size());
    const bool hasFirst = !typed.empty() && typed[0].has_value();
    const bool hasSecond = typed.size() > 1 && typed[1].has_value();
    const double first = hasFirst ? typed[0].value_or(0.0) : 0.0;
    const double second = hasSecond ? typed[1].value_or(0.0) : 0.0;
    const bool isLength = step.measure != Measure::Place && step.measure != Measure::Turn && step.measure != Measure::None;
    if ((isLength && hasFirst && first <= 0.0) || (step.measure == Measure::Box && hasSecond && second <= 0.0)) {
        return std::nullopt; // Nothing has such a size.
    }
    switch (step.measure) {
    case Measure::None: break;
    case Measure::Place: return Vec2{hasFirst ? first : at.u, hasSecond ? second : at.v};
    case Measure::Polar:
    case Measure::Across: {
        const Vec2 from = clicks.back();
        const Vec2 way = hasSecond ? Toward(second) : Unit(Minus(at, from));
        const double length = hasFirst ? first / step.factor : std::max(Dot(Minus(at, from), way), 0.0);
        return Plus(from, way, length);
    }
    case Measure::Box: {
        const Vec2 from = clicks.back();
        return Vec2{hasFirst ? from.u + SignOf(at.u - from.u) * first / step.factor : at.u,
                    hasSecond ? from.v + SignOf(at.v - from.v) * second / step.factor : at.v};
    }
    case Measure::Beside: {
        if (!hasFirst) {
            return at;
        }
        const Vec2 across = Left(Unit(Minus(clicks[1], clicks[0])));
        const double now = Dot(Minus(at, clicks[0]), across);
        return Plus(at, across, SignOf(now) * first / step.factor - now);
    }
    case Measure::Bulge: {
        if (!hasFirst) {
            return at;
        }
        const double half = 0.5 * Distance(clicks[0], clicks[1]);
        if (first < half - kSmallest) {
            return std::nullopt; // The ends are further apart than the circle is wide.
        }
        const Vec2 middle = Plus(clicks[0], Minus(clicks[1], clicks[0]), 0.5);
        const Vec2 across = Left(Unit(Minus(clicks[1], clicks[0])));
        const double now = Dot(Minus(at, middle), across);
        const double rest = std::sqrt(std::max(first * first - half * half, 0.0));
        return Plus(middle, across, SignOf(now) * (std::abs(now) > half ? first + rest : first - rest));
    }
    case Measure::Turn: {
        const Vec2 from = Minus(clicks[1], clicks[0]);
        const double radius = std::hypot(from.u, from.v);
        double turn = TurnBetween(from, Minus(at, clicks[0]));
        if (hasFirst) {
            if (first == 0.0 || std::abs(first) >= 360.0) {
                return std::nullopt;
            }
            turn = SignOf(turn) * first;
        }
        return Plus(clicks[0], Toward(AngleOf(from) + turn), radius);
    }
    case Measure::BesideArc: {
        const auto arc = CenterArcOf(shape, clicks);
        if (!hasFirst || !arc) {
            return at;
        }
        const double now = Distance(at, arc->first) - arc->second;
        return Plus(arc->first, Unit(Minus(at, arc->first)), arc->second + SignOf(now) * first / step.factor);
    }
    }
    return at;
}

} // namespace spark3d::sketch
