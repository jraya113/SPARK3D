#include "spark3d/scan/placing.hpp"

#include "vectors.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::scan {

namespace {

Vec3 WayOf(Side side) {
    switch (side) {
    case Side::Bottom: return {0.0, 0.0, -1.0};
    case Side::Top: return {0.0, 0.0, 1.0};
    case Side::Front: return {0.0, -1.0, 0.0};
    case Side::Back: return {0.0, 1.0, 0.0};
    case Side::Left: return {-1.0, 0.0, 0.0};
    case Side::Right: break;
    }
    return {1.0, 0.0, 0.0};
}

/// An axis that brings `from` to `to`, which point almost opposite ways, and lies as near as it can to X, or to Z for the sides.
/// The shortest turn would do as well, but its axis then hangs on the last digits, and the scan would come out askew.
Vec3 HalfTurnAxis(const Vec3& from, const Vec3& to) {
    const Vec3 wanted = std::abs(to.z) > 0.5 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 0.0, 1.0};
    const Vec3 between = Unit(Minus(from, to));
    return Unit(Add(wanted, between, -Dot(wanted, between)));
}

/// `v` turned around `axis`, which has length 1.
Vec3 Turned(const Vec3& v, const Vec3& axis, double angle) {
    return Add(Add(Times(v, std::cos(angle)), Cross(axis, v), std::sin(angle)), axis, Dot(axis, v) * (1.0 - std::cos(angle)));
}

} // namespace

Vec3 Motion::Moved(const Vec3& point) const {
    return Add(Turned(point, axis, angleDeg * std::numbers::pi / 180.0), shift);
}

Result<Motion> MotionTo(const Placing& placing, const std::vector<Vec3>& points) {
    using Out = Result<Motion>;
    if (placing.flat.kind != RegionKind::Plane) {
        return Out::Failure("Pick a flat region that shows which way is down");
    }
    const Vec3 from = Unit(placing.flat.axis);
    const Vec3 to = WayOf(placing.side);
    // The shortest turn that brings the flat side to where it belongs, or about half a turn around a main axis
    const double cosine = Dot(from, to);
    const Vec3 hinge = cosine < -0.99 ? HalfTurnAxis(from, to) : cosine > 1.0 - 1.0e-12 ? SquareTo(from) : Unit(Cross(from, to));
    const double along = Dot(from, hinge); // Not zero only for the half turn
    const double first = std::atan2(Dot(hinge, Cross(from, to)), cosine - along * along);

    // Seen from the positive end of the axis, whichever way the flat side faces
    double second = (to.x + to.y + to.z) * placing.quarterTurns * 0.5 * std::numbers::pi;
    if (placing.square) {
        const auto kind = placing.square->kind;
        if (kind != RegionKind::Plane && kind != RegionKind::Cylinder && kind != RegionKind::Cone && kind != RegionKind::Ring) {
            return Out::Failure("Pick a flat region, or one with an axis, for the direction");
        }
        const Vec3 turned = Turned(placing.square->axis, hinge, first);
        const Vec3 across = Add(turned, to, -Dot(turned, to));
        if (Norm(across) < 0.1) {
            return Out::Failure("The direction must not point the same way as the flat side");
        }
        double nearest = 10.0;
        for (const Vec3& axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}, Vec3{-1, 0, 0}, Vec3{0, -1, 0}, Vec3{0, 0, -1}}) {
            if (std::abs(Dot(axis, to)) < 0.5) {
                const double angle = std::atan2(Dot(Cross(across, axis), to), Dot(across, axis));
                nearest = std::abs(angle) < std::abs(nearest) - 1.0e-9 ? angle : nearest;
            }
        }
        second += nearest;
    }
    const auto turn = [&](const Vec3& v) { return Turned(Turned(v, hinge, first), to, second); };

    Vec3 at{}; // What comes to the origin, already turned
    if (placing.center) {
        if (placing.center->kind == RegionKind::Plane || placing.center->kind == RegionKind::Free) {
            return Out::Failure("Pick a round region for the center");
        }
        // Where its axis goes through the flat side
        const Vec3 axis = placing.center->kind == RegionKind::Ball ? from : placing.center->axis;
        const double lean = Dot(axis, from);
        Vec3 middle = placing.center->origin;
        if (std::abs(lean) > 0.1) {
            middle = Add(middle, axis, Dot(Minus(placing.flat.origin, middle), from) / lean);
        }
        at = turn(middle);
    } else if (!points.empty()) {
        Vec3 low = turn(points.front()), high = low;
        for (const auto& point : points) {
            const Vec3 p = turn(point);
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        at = Times(Add(low, high), 0.5);
    }
    const double height = Dot(turn(placing.flat.origin), to);
    // Both turns in one, as quaternions
    const double w1 = std::cos(0.5 * first), w2 = std::cos(0.5 * second);
    const Vec3 v1 = Times(hinge, std::sin(0.5 * first)), v2 = Times(to, std::sin(0.5 * second));
    const Vec3 v = Add(Add(Times(v1, w2), v2, w1), Cross(v2, v1));
    const double w = w1 * w2 - Dot(v1, v2);
    Motion motion;
    if (Norm(v) > 1.0e-12) {
        motion.axis = Unit(v);
        motion.angleDeg = 2.0 * std::atan2(Norm(v), w) * 180.0 / std::numbers::pi;
        if (motion.angleDeg > 180.0) {
            motion.axis = Times(motion.axis, -1.0);
            motion.angleDeg = 360.0 - motion.angleDeg;
        }
    }
    motion.shift = Add(Times(Add(at, to, -Dot(at, to)), -1.0), to, -height);
    return Out::Success(motion);
}

} // namespace spark3d::scan
