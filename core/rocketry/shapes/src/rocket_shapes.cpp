#include "spark3d/rocketry/rocket_shapes.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::rocketry {

namespace {

using kernel::ProfileCurve;
using kernel::Shape;
using kernel::Vec2;
using Kind = kernel::SketchCurveKind;
using Made = kernel::Result<Shape>;

constexpr double kMm = 1000.0;
constexpr double kSame = 1.0e-6;
constexpr int kProfilePoints = 40;

/// Collects a closed outline of lines and smooth curves.
class Outline {
public:
    explicit Outline(const Vec2& start) : at_(start) {}

    void LineTo(const Vec2& to) {
        if (std::hypot(to.u - at_.u, to.v - at_.v) > kSame) {
            curves_.push_back({Kind::Line, {at_, to}, 0.0});
            at_ = to;
        }
    }
    /// Goes to the first point in a line, and then through all of them.
    void Through(const std::vector<Vec2>& points) {
        LineTo(points.front());
        std::vector<Vec2> kept{at_};
        for (std::size_t i = 1; i < points.size(); ++i) {
            if (std::hypot(points[i].u - kept.back().u, points[i].v - kept.back().v) > 1.0e-3) {
                kept.push_back(points[i]);
            }
        }
        if (kept.size() < 2) {
            LineTo(points.back());
            return;
        }
        kept.back() = points.back();
        curves_.push_back({kept.size() == 2 ? Kind::Line : Kind::Spline, kept, 0.0});
        at_ = kept.back();
    }
    [[nodiscard]] const std::vector<ProfileCurve>& Curves() const { return curves_; }

private:
    Vec2 at_;
    std::vector<ProfileCurve> curves_;
};

bool IsStraight(const rocketry::BodySection& s) {
    return std::abs(s.foreRadius - s.aftRadius) < 1.0e-9 || s.shape == rocketry::NoseShape::Conical;
}

/// Radii along the piece, close together near both ends, where round noses curve the most.
std::vector<Vec2> Profile(const rocketry::BodySection& s, double from, double to) {
    const int steps = IsStraight(s) ? 1 : kProfilePoints;
    std::vector<Vec2> points;
    for (int i = 0; i <= steps; ++i) {
        const double share = 0.5 - 0.5 * std::cos(std::numbers::pi * i / steps);
        const double x = from + (to - from) * share;
        points.push_back({kMm * s.RadiusAt(x), -kMm * x});
    }
    return points;
}

/// Radius of the hollow inside at `x`, with the wall measured at a right angle to the surface.
double InnerRadius(const rocketry::BodySection& s, double x) {
    const double step = 1.0e-4 * s.length;
    const double before = std::max(0.0, x - step);
    const double after = std::min(s.length, x + step);
    const double slope = (s.RadiusAt(after) - s.RadiusAt(before)) / (after - before);
    return s.RadiusAt(x) - s.wallThickness * std::hypot(1.0, slope);
}

} // namespace

Made MakeRocketSection(const rocketry::BodySection& s, const RocketShoulder& front, const RocketShoulder& rear) {
    const double wall = s.wallThickness;
    const auto fits = [&](const RocketShoulder& shoulder, double radius) {
        return shoulder.length <= 0.0 || (shoulder.outerRadius > 0.0 && shoulder.outerRadius <= radius);
    };
    if (s.length <= 0.0 || (s.foreRadius <= 0.0 && s.aftRadius <= 0.0)) {
        return Made::Failure("The part needs a length and a diameter");
    }
    if (!fits(front, s.foreRadius) || !fits(rear, s.aftRadius)) {
        return Made::Failure("The shoulder is thicker than the part that it belongs to");
    }
    const double top = kMm * std::max(0.0, front.length);
    const double bottom = -kMm * (s.length + std::max(0.0, rear.length));

    // The outside, from the axis at the top to the axis at the bottom.
    Outline outside({0.0, top});
    if (top > 0.0) {
        outside.LineTo({kMm * front.outerRadius, top});
        outside.LineTo({kMm * front.outerRadius, 0.0});
    }
    outside.Through(Profile(s, 0.0, s.length));
    if (rear.length > 0.0) {
        outside.LineTo({kMm * rear.outerRadius, -kMm * s.length});
        outside.LineTo({kMm * rear.outerRadius, bottom});
    }
    if (wall >= std::max(s.foreRadius, s.aftRadius)) {
        outside.LineTo({0.0, bottom});
        outside.LineTo({0.0, top});
        return kernel::TurnOutline(outside.Curves());
    }

    // Then back up along the inside. Where the wall fills the piece, the hollow ends. Next to a
    // shoulder it steps in to the inside of the shoulder.
    const double ends = std::min(wall, 0.25 * s.length);
    double from = front.length > 0.0 ? ends : 0.0;
    double to = rear.length > 0.0 ? s.length - ends : s.length;
    const auto hollow = [&](double x) { return InnerRadius(s, x) > 0.0; };
    const auto boundary = [&](double solid, double open) {
        for (int i = 0; i < 60; ++i) {
            const double middle = 0.5 * (solid + open);
            (hollow(middle) ? open : solid) = middle;
        }
        return open;
    };
    const bool opensAtFront = hollow(from);
    const bool opensAtRear = hollow(to);
    if (!opensAtFront && !opensAtRear) {
        return Made::Failure("The wall is too thick for this shape. Set it to 0 for a solid part");
    }
    if (!opensAtFront) {
        from = boundary(from, to);
    } else if (!opensAtRear) {
        to = boundary(to, from);
    }
    const auto inShoulder = [&](const RocketShoulder& shoulder) { return kMm * (shoulder.outerRadius - wall); };
    if ((front.length > 0.0 && opensAtFront && inShoulder(front) <= 0.0) ||
        (rear.length > 0.0 && opensAtRear && inShoulder(rear) <= 0.0)) {
        return Made::Failure("The wall is too thick for the shoulder");
    }
    if (rear.length > 0.0 && opensAtRear) {
        outside.LineTo({inShoulder(rear), bottom});
        outside.LineTo({inShoulder(rear), -kMm * to});
    } else if (!opensAtRear) {
        outside.LineTo({0.0, bottom});
        outside.LineTo({0.0, -kMm * to});
    }
    const int steps = IsStraight(s) ? 1 : kProfilePoints;
    std::vector<Vec2> inner;
    for (int i = 0; i <= steps; ++i) {
        const double share = 0.5 - 0.5 * std::cos(std::numbers::pi * i / steps);
        const double x = to + (from - to) * share;
        inner.push_back({kMm * std::max(0.0, InnerRadius(s, x)), -kMm * x});
    }
    if (!opensAtFront) {
        inner.back().u = 0.0;
    }
    if (!opensAtRear) {
        inner.front().u = 0.0;
    }
    outside.Through(inner);
    if (front.length > 0.0 && opensAtFront) {
        outside.LineTo({inShoulder(front), -kMm * from});
        outside.LineTo({inShoulder(front), top});
    }
    if (opensAtFront) {
        // The outline began on the axis, but the piece is open at the top.
        auto curves = outside.Curves();
        const Vec2 end = curves.back().points.back();
        auto& first = curves.front();
        if (first.kind != Kind::Line || first.points.front().u != 0.0) {
            return Made::Failure("The outline could not be built");
        }
        first.points.front() = end;
        return kernel::TurnOutline(curves);
    }
    outside.LineTo({0.0, top});
    return kernel::TurnOutline(outside.Curves());
}

Made MakeRocketTube(double length, double outerRadius, double innerRadius) {
    if (length <= 0.0 || innerRadius < 0.0 || outerRadius <= innerRadius) {
        return Made::Failure("The tube needs a length and a wall");
    }
    const double bottom = -kMm * length;
    return kernel::TurnPolygon({{kMm * innerRadius, 0.0},
                                {kMm * innerRadius, bottom},
                                {kMm * outerRadius, bottom},
                                {kMm * outerRadius, 0.0}});
}

Made MakeRailButton(const rocketry::RailButton& button, double bodyRadius, double angleDegrees) {
    const double slot = button.height - button.rimThickness;
    if (button.innerRadius <= 0.0 || button.outerRadius <= button.innerRadius || button.baseThickness <= 0.0 || button.rimThickness <= 0.0 || slot <= button.baseThickness) {
        return Made::Failure("The rail button needs a base, a narrow middle and a wide rim");
    }
    const double outer = kMm * button.outerRadius;
    const double inner = kMm * button.innerRadius;
    const auto turned = kernel::TurnPolygon({{0.0, 0.0},
                                             {outer, 0.0},
                                             {outer, kMm * button.baseThickness},
                                             {inner, kMm * button.baseThickness},
                                             {inner, kMm * slot},
                                             {outer, kMm * slot},
                                             {outer, kMm * button.height},
                                             {0.0, kMm * button.height}});
    if (!turned) {
        return turned;
    }
    const double angle = angleDegrees * std::numbers::pi / 180.0;
    const kernel::Vec3 out{std::cos(angle), std::sin(angle), 0.0};
    return kernel::PlaceOnFrame(turned.value, {{kMm * bodyRadius * out.x, kMm * bodyRadius * out.y, 0.0},
                                               out,
                                               {0.0, 0.0, 1.0}});
}

std::vector<Vec2> TubePlaces(int count, double outerRadius) {
    constexpr double kGap = 0.0002;
    if (count <= 1) {
        return {{0.0, 0.0}};
    }
    const int around = std::min(count, 6);
    const double radius = (outerRadius + 0.5 * kGap) / std::sin(std::numbers::pi / around);
    std::vector<Vec2> places;
    for (int i = 0; i < around; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / around;
        places.push_back({radius * std::cos(angle), radius * std::sin(angle)});
    }
    if (count > around) {
        places.push_back({0.0, 0.0});
    }
    return places;
}

Made MakeCenteringRing(double thickness, double outerRadius, double holeRadius, const std::vector<Vec2>& holes) {
    if (holes.size() == 1) {
        return MakeRocketTube(thickness, outerRadius, holeRadius);
    }
    auto ring = MakeRocketTube(thickness, outerRadius, 0.0);
    // A little longer than the ring, so that no faces lie in each other.
    const auto drill = MakeRocketTube(3.0 * thickness, holeRadius, 0.0);
    for (const Vec2& hole : holes) {
        if (!ring || !drill) {
            break;
        }
        const auto placed = kernel::TranslateShape(drill.value, {kMm * hole.u, kMm * hole.v, kMm * thickness});
        ring = placed ? kernel::KernelAdapter::Boolean(ring.value, placed.value, kernel::BooleanOp::Cut) : placed;
    }
    return drill ? ring : drill;
}

Made MakeRocketFin(const rocketry::FinSet& fins, double bodyRadius, double angleDegrees) {
    const double half = 0.5 * fins.thickness;
    if (fins.outline.size() < 3 || half <= 0.0 || half >= bodyRadius) {
        return Made::Failure("The fin needs an outline, and a thickness below the diameter of the tube");
    }
    // The edges of the flat root touch the round tube.
    const double root = std::sqrt(bodyRadius * bodyRadius - half * half);
    // u runs out from the body and v up to the nose.
    const auto at = [&](const rocketry::FinPoint& p) { return Vec2{kMm * p.y, -kMm * p.x}; };
    Outline outline(at(fins.outline.back()));
    outline.LineTo(at(fins.outline.front()));
    if (fins.isSmooth) {
        std::vector<Vec2> points;
        const std::size_t step = std::max<std::size_t>(1, fins.outline.size() / 36);
        for (std::size_t i = 0; i + 1 < fins.outline.size(); i += step) {
            points.push_back(at(fins.outline[i]));
        }
        points.push_back(at(fins.outline.back()));
        outline.Through(points);
    } else {
        for (const auto& p : fins.outline) {
            outline.LineTo(at(p));
        }
    }
    const auto plate = kernel::ExtrudeOutline(outline.Curves(), 2.0 * kMm * half);
    if (!plate) {
        return plate;
    }
    const double angle = angleDegrees * std::numbers::pi / 180.0;
    const kernel::Vec3 out{std::cos(angle), std::sin(angle), 0.0};
    const kernel::Vec3 normal{std::sin(angle), -std::cos(angle), 0.0}; // `out` x up
    return kernel::PlaceOnFrame(plate.value, {{kMm * (root * out.x - half * normal.x),
                                               kMm * (root * out.y - half * normal.y), 0.0},
                                              normal,
                                              out});
}

} // namespace spark3d::rocketry
