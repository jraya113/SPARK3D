#include "drive_outlines.hpp"

#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::generators {

using kernel::SketchCurveKind;
using kernel::Vec2;

namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kDegree = kPi / 180.0;
constexpr double kSame = 1.0e-6;

} // namespace

Vec2 Polar(double radius, double angle) { return {radius * std::cos(angle), radius * std::sin(angle)}; }

void Loop::To(const Vec2& to) {
    if (started_ && std::hypot(to.u - at_.u, to.v - at_.v) > kSame) {
        curves.push_back({SketchCurveKind::Line, {at_, to}, 0.0});
    }
    first_ = started_ ? first_ : to;
    started_ = true;
    at_ = to;
}

void Loop::Around(const Vec2& center, const Vec2& to, bool left) {
    curves.push_back({SketchCurveKind::Arc, left ? std::vector<Vec2>{center, at_, to} : std::vector<Vec2>{center, to, at_}, 0.0});
    at_ = to;
}

double ChainRadius(double pitch, int teeth) { return 0.5 * pitch / std::sin(kPi / teeth); }

kernel::Result<std::vector<kernel::ProfileCurve>> SprocketOutline(double pitch, double rollerDiameter, int teeth, double tip, double turn) {
    using Out = kernel::Result<std::vector<kernel::ProfileCurve>>;
    const double radius = ChainRadius(pitch, teeth);
    const double seat = 0.505 * rollerDiameter + 0.034 * std::cbrt(rollerDiameter);
    const double open = 0.5 * (130.0 - 90.0 / teeth) * kDegree; // Half the angle in which a roller lies
    const double flank = 0.12 * rollerDiameter * (teeth + 2);
    const double tooth = kPi / teeth;
    // Around the roller at (radius, 0): the seat ends here, and the flank bends the other way.
    const Vec2 roller{radius, 0.0};
    const Vec2 way{-std::cos(open), std::sin(open)};
    const Vec2 end{roller.u + seat * way.u, roller.v + seat * way.v};
    const Vec2 center{roller.u + (seat + flank) * way.u, roller.v + (seat + flank) * way.v};
    // Along the flank until the tip circle or the middle of the tooth
    const double from = std::atan2(end.v - center.v, end.u - center.u);
    double at = from;
    Vec2 top = end;
    for (int i = 1; i <= 4000; ++i) {
        const double angle = from + i * 0.5 * kPi / 4000.0;
        const Vec2 p{center.u + flank * std::cos(angle), center.v + flank * std::sin(angle)};
        if (std::hypot(p.u, p.v) > tip || std::atan2(p.v, p.u) > tooth - 1.0e-4) {
            break;
        }
        at = angle;
        top = p;
    }
    if (at == from) {
        return Out::Failure("The sprocket has too few teeth");
    }
    const auto turned = [&](const Vec2& p, double angle) {
        return Vec2{p.u * std::cos(angle) - p.v * std::sin(angle), p.u * std::sin(angle) + p.v * std::cos(angle)};
    };
    const auto mirrored = [](const Vec2& p) { return Vec2{p.u, -p.v}; };
    Loop loop;
    loop.To(turned(mirrored(top), turn));
    for (int i = 0; i < teeth; ++i) {
        const double angle = turn + 2.0 * i * tooth;
        loop.Around(turned(mirrored(center), angle), turned(mirrored(end), angle), true);
        loop.Around(turned(roller, angle), turned(end, angle), false);
        loop.Around(turned(center, angle), turned(top, angle), true);
        loop.To(turned(mirrored(top), angle + 2.0 * tooth));
    }
    return Out::Success(std::move(loop.curves));
}

} // namespace spark3d::generators
