#include "bearing_shapes.hpp"

#include "shape_tools.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::generators::bearings {

using kernel::KernelAdapter;
using kernel::Vec2;
using kernel::Vec3;
using parts::Block;
using parts::Drilled;
using parts::Fused;
using parts::Rod;
using parts::RodAlong;
using parts::Together;
using parts::Without;

namespace {

constexpr double kDegree = std::numbers::pi / 180.0;

double WallOf(const Size& s) {
    return 0.5 * (s.outer - s.bore);
}
double CircleOf(const Size& s) {
    return 0.5 * (s.outer + s.bore);
}
Made Groove(double circle, double ball, double level) {
    return KernelAdapter::MakeTorus(0.5 * circle, 0.52 * ball, {{0.0, 0.0, level}, {0, 0, 1}});
}

/// Rows of the same balls or rollers at both sides of the middle.
Made TwoRows(const std::vector<Made>& rings, const Made& lower, const Made& upper, double size, double circle) {
    const auto first = Assemble(rings, lower, size, circle);
    const auto second = Assemble({}, upper, size, circle);
    return first && second ? Together({first, second}) : first ? second : first;
}

} // namespace

Made Ring(double inner, double outer, double from, double to, double chamfer) {
    const double c = chamfer;
    return kernel::TurnPolygon({{inner + c, from}, {outer - c, from}, {outer, from + c}, {outer, to - c},
                                {outer - c, to}, {inner + c, to}, {inner, to - c}, {inner, from + c}});
}

Made Assemble(const std::vector<Made>& parts, const Made& element, double elementSize, double circle) {
    std::vector<kernel::Shape> all;
    for (const auto& part : parts) {
        if (!part) {
            return part;
        }
        all.push_back(part.value);
    }
    if (!element) {
        return element;
    }
    const int count = std::max(6, static_cast<int>(std::numbers::pi * circle / (1.55 * elementSize)));
    for (int i = 0; i < count; ++i) {
        const auto turned = kernel::RotateShape(element.value, {}, 360.0 * i / count);
        if (!turned) {
            return turned;
        }
        all.push_back(turned.value);
    }
    return kernel::MakeCompound(all);
}

Made DeepGroove(const Size& s, const BallOptions& options) {
    const double wall = WallOf(s);
    const double circle = CircleOf(s);
    const double middle = 0.5 * s.width;
    const double chamfer = 0.05 * wall;
    const double inside = 0.5 * circle - 0.18 * wall;
    const double outside = 0.5 * circle + 0.18 * wall;
    const double ball = std::min(0.6 * wall, (options.shields ? 0.78 : 0.85) * s.width);
    const auto groove = Groove(circle, ball, middle);
    auto outer = Ring(outside, 0.5 * s.outer, 0.0, s.width, chamfer);
    if (options.flange > 0.0) {
        outer = Fused(outer, Ring(0.5 * s.outer - 2.0 * chamfer, 0.5 * options.flange, 0.0, options.flangeWidth, 0.0));
    }
    if (options.angular) {
        outer = Without(outer, Rod(2.0 * outside + 0.2 * wall, middle, s.width + 1.0));
    }
    std::vector<Made> parts{Without(Ring(0.5 * s.bore, inside, 0.0, s.width, chamfer), groove), Without(outer, groove)};
    if (options.shields) {
        for (const double from : {0.03 * s.width, 0.93 * s.width}) {
            parts.push_back(Ring(inside + 0.03 * wall, outside - 0.01 * wall, from, from + 0.04 * s.width, 0.0));
        }
    }
    return Assemble(parts, KernelAdapter::MakeSphere(0.5 * ball, {0.5 * circle, 0.0, middle}), ball, circle);
}

Made SelfAligning(const Size& s) {
    const double wall = WallOf(s);
    const double circle = CircleOf(s);
    const double middle = 0.5 * s.width;
    const double ball = std::min(0.42 * wall, 0.36 * s.width);
    const double row = 0.21 * s.width; // From the middle
    const double seat = std::hypot(0.5 * circle, row) + 0.51 * ball;
    auto inner = Ring(0.5 * s.bore, 0.5 * circle - 0.2 * ball, 0.0, s.width, 0.05 * wall);
    for (const double level : {middle - row, middle + row}) {
        inner = Without(inner, Groove(circle, ball, level));
    }
    const auto outer = Without(Ring(0.5 * circle, 0.5 * s.outer, 0.0, s.width, 0.05 * wall), KernelAdapter::MakeSphere(seat, {0.0, 0.0, middle}));
    const auto at = [&](double level) { return KernelAdapter::MakeSphere(0.5 * ball, {0.5 * circle, 0.0, level}); };
    return TwoRows({inner, outer}, at(middle - row), at(middle + row), ball, circle);
}

Made DoubleRow(const Size& s) {
    const double wall = WallOf(s);
    const double circle = CircleOf(s);
    const double middle = 0.5 * s.width;
    const double ball = std::min(0.5 * wall, 0.4 * s.width);
    const double row = 0.23 * s.width;
    auto inner = Ring(0.5 * s.bore, 0.5 * circle - 0.18 * wall, 0.0, s.width, 0.05 * wall);
    auto outer = Ring(0.5 * circle + 0.18 * wall, 0.5 * s.outer, 0.0, s.width, 0.05 * wall);
    for (const double level : {middle - row, middle + row}) {
        const auto groove = Groove(circle, ball, level);
        inner = Without(inner, groove);
        outer = Without(outer, groove);
    }
    const auto at = [&](double level) { return KernelAdapter::MakeSphere(0.5 * ball, {0.5 * circle, 0.0, level}); };
    return TwoRows({inner, outer}, at(middle - row), at(middle + row), ball, circle);
}

Made PlainInnerRollers(const Size& s) {
    const double wall = WallOf(s);
    const double circle = CircleOf(s);
    const double roller = 0.56 * wall;
    const double length = 0.6 * s.width;
    const double from = 0.5 * (s.width - length);
    const auto groove = Ring(0.5 * (circle - roller), 0.5 * circle + 0.51 * roller, from - 0.02 * s.width, from + length + 0.02 * s.width, 0.0);
    return Assemble({Ring(0.5 * s.bore, 0.5 * circle - 0.51 * roller, 0.0, s.width, 0.05 * wall),
                     Without(Ring(0.5 * circle + 0.18 * wall, 0.5 * s.outer, 0.0, s.width, 0.05 * wall), groove)},
                    KernelAdapter::MakeCylinder(0.5 * roller, length, {{0.5 * circle, 0.0, from}, {0, 0, 1}}), roller, circle);
}

Made SphericalRollers(const Size& s) {
    const double wall = WallOf(s);
    const double circle = CircleOf(s);
    const double middle = 0.5 * s.width;
    const double roller = 0.4 * wall;
    const double length = 0.34 * s.width;
    const double row = 0.24 * s.width;
    const double lean = 8.0 * kDegree;
    // The far corners of a roller say how large the round seat is, and the near ones where the inner ring ends.
    double seat = 0.0;
    double inside = 0.5 * circle;
    for (const double along : {-0.5 * length, 0.5 * length}) {
        for (const double across : {-0.5 * roller, 0.5 * roller}) {
            const double r = 0.5 * circle + across * std::cos(lean) - along * std::sin(lean);
            const double z = row + across * std::sin(lean) + along * std::cos(lean);
            seat = std::max(seat, std::hypot(r, z));
            inside = std::min(inside, r);
        }
    }
    const double room = 0.01 * wall;
    const auto at = [&](double side) {
        const Vec3 along{-std::sin(lean), 0.0, side * std::cos(lean)};
        const double half = 0.5 * length;
        return RodAlong(roller, {0.5 * circle - half * along.x, 0.0, middle + side * row - half * along.z}, along, length);
    };
    return TwoRows({Ring(0.5 * s.bore, inside - room, 0.0, s.width, 0.05 * wall),
                    Without(Ring(0.5 * circle, 0.5 * s.outer, 0.0, s.width, 0.05 * wall),
                            KernelAdapter::MakeSphere(seat + room, {0.0, 0.0, middle}))},
                   at(-1.0), at(1.0), roller, circle);
}

Made TaperedRollers(const Size& s, double inner, double cup) {
    const double wall = WallOf(s);
    const double pitch = 0.5 * CircleOf(s);
    const double roller = 0.42 * wall; // In the middle of its length
    const double length = 0.72 * cup;
    const double level = 0.5 * cup + 0.06 * s.width;
    const double lean = 12.0 * kDegree;
    const double taper = 1.6 * kDegree;
    const double room = 0.01 * wall;
    const auto cupAt = [&](double z) { return pitch + 0.5 * roller / std::cos(lean) + room + (z - level) * std::tan(lean + taper); };
    const auto coneAt = [&](double z) { return pitch - 0.5 * roller / std::cos(lean) - room + (z - level) * std::tan(lean - taper); };
    const double from = s.width - inner;
    const double rib = level + 0.5 * length * std::cos(lean) + 0.5 * roller * std::sin(lean) + room; // Where the large ends of the rollers rest
    const auto outerRing = kernel::TurnPolygon({{cupAt(0.0), 0.0}, {0.5 * s.outer, 0.0}, {0.5 * s.outer, cup}, {cupAt(cup), cup}});
    const auto innerRing = kernel::TurnPolygon({{0.5 * s.bore, from}, {coneAt(from), from}, {coneAt(rib), rib}, {coneAt(rib) + 0.4 * roller, rib},
                                                {coneAt(rib) + 0.4 * roller, s.width}, {0.5 * s.bore, s.width}});
    const Vec3 along{std::sin(lean), 0.0, std::cos(lean)};
    const double grows = 0.5 * length * std::tan(taper);
    const auto element = KernelAdapter::MakeCone(0.5 * roller - grows, 0.5 * roller + grows, length,
                                                 {{pitch - 0.5 * length * along.x, 0.0, level - 0.5 * length * along.z}, along});
    return Assemble({innerRing, outerRing}, element, roller, 2.0 * pitch);
}

Made ThrustBalls(const Size& s) {
    const double wall = WallOf(s);
    const double circle = CircleOf(s);
    const double middle = 0.5 * s.width;
    const double chamfer = 0.05 * wall;
    const double inner = 0.5 * s.bore;
    const double outer = 0.5 * s.outer;
    const double ball = std::min(0.55 * s.width, 0.75 * wall);
    const double gap = 0.5 * ball; // Between the two washers
    const auto groove = Groove(circle, ball, middle);
    return Assemble({Without(Ring(inner, outer - 0.02 * wall, 0.0, middle - 0.5 * gap, chamfer), groove),
                     Without(Ring(inner + 0.05 * wall, outer, middle + 0.5 * gap, s.width, chamfer), groove)},
                    KernelAdapter::MakeSphere(0.5 * ball, {0.5 * circle, 0.0, middle}), ball, circle);
}

Made ThrustNeedles(const Size& s) {
    const double wall = WallOf(s);
    const double length = 0.7 * wall;
    const double middle = 0.5 * s.width;
    const auto needle = RodAlong(s.width, {0.5 * CircleOf(s) - 0.5 * length, 0.0, middle}, {1, 0, 0}, length);
    // At the inner ends, the needles need the most room.
    const double inner = 0.5 * CircleOf(s) - 0.5 * length;
    const auto needles = Assemble({}, needle, 1.3 * s.width, 2.0 * inner);
    return Fused(Ring(0.5 * s.bore, 0.5 * s.outer, 0.2 * s.width, 0.8 * s.width, 0.0), needles);
}

Made DrawnNeedles(const Size& s, bool closed) {
    const double wall = WallOf(s);
    const double shell = std::clamp(0.3 * wall, 0.4, 1.0);
    const double inner = 0.5 * s.bore + 0.12 * wall; // The rims leave the shaft free
    const double outer = 0.5 * s.outer;
    const double top = s.width;
    std::vector<Vec2> outline{{outer, 0.0}, {outer, top}, {inner, top}, {inner, top - shell}, {outer - shell, top - shell}, {outer - shell, shell}};
    if (closed) {
        outline.insert(outline.end(), {{0.0, shell}, {0.0, 0.0}});
    } else {
        outline.insert(outline.end(), {{inner, shell}, {inner, 0.0}});
    }
    const double room = 0.02 * wall;
    const double needle = wall - shell - room;
    const double circle = s.bore + needle;
    return Assemble({kernel::TurnPolygon(outline)}, Rod(needle, shell + room, top - shell - room, {0.5 * circle, 0.0}), 0.9 * needle, circle);
}

Made RingNeedles(const Size& s) {
    const double wall = WallOf(s);
    const double needle = 0.5 * wall;
    const double circle = s.bore + needle;
    const double end = 0.14 * s.width;
    const auto groove = Ring(0.4 * s.bore, 0.5 * s.bore + 1.03 * needle, end, s.width - end, 0.0);
    return Assemble({Without(Ring(0.5 * s.bore + 0.3 * needle, 0.5 * s.outer, 0.0, s.width, 0.05 * wall), groove)},
                    Rod(needle, end + 0.01 * s.width, s.width - end - 0.01 * s.width, {0.5 * circle, 0.0}), needle, circle);
}

Made InsertBearing(const Insert& insert, double middle) {
    const Size& s = insert.size;
    const double from = middle - insert.offset;
    const double half = 0.5 * insert.ring;
    // Small bores use the insert of a larger one, whose bore is about half of the outside.
    const double wall = 0.5 * (s.outer - std::max(s.bore, 0.5 * s.outer));
    const double pitch = 0.5 * (s.outer - wall);
    const double ball = std::min(0.5 * wall, 0.8 * insert.ring);
    const auto groove = Groove(2.0 * pitch, ball, middle);
    const double inside = pitch - 0.2 * wall;
    const double screw = 0.12 * s.outer; // The set screws that hold the shaft
    auto inner = Without(Ring(0.5 * s.bore, inside, from, from + s.width, 0.02 * s.bore), groove);
    const double level = from + s.width - 0.8 * screw;
    if (level - 0.5 * screw > middle + half) {
        inner = Without(inner, RodAlong(screw, {0.0, 0.0, level}, {1, 0, 0}, s.outer));
        inner = Without(inner, RodAlong(screw, {0.0, 0.0, level}, {std::cos(120.0 * kDegree), std::sin(120.0 * kDegree), 0.0}, s.outer));
    }
    const auto outer = Without(parts::Combine(Ring(pitch + 0.2 * wall, 0.5 * s.outer + 1.0, middle - half, middle + half, 0.0),
                                              KernelAdapter::MakeSphere(0.5 * s.outer, {0.0, 0.0, middle}), kernel::BooleanOp::Common),
                               groove);
    return Assemble({inner, outer}, KernelAdapter::MakeSphere(0.5 * ball, {pitch, 0.0, middle}), ball, 2.0 * pitch);
}

namespace {

/// What a housing leaves free for the insert: its round seat, and the openings at both sides.
Made SeatOf(const Insert& insert, double middle) {
    const double open = 0.88 * insert.size.outer;
    return Fused(KernelAdapter::MakeSphere(0.5 * insert.size.outer + 0.05, {0.0, 0.0, middle}), Rod(open, middle - 500.0, middle + 500.0));
}

} // namespace

Made PillowBlockUnit(const Insert& insert, const PillowBlock& b) {
    const double half = 0.5 * b.width;
    const double body = 0.5 * std::max(insert.ring * 1.25, 0.62 * b.width);
    const double round = b.top - b.height;
    auto housing = Fused(Block({-0.5 * b.length, -half, 0.0}, {0.5 * b.length, half, b.foot}),
                         Fused(RodAlong(2.0 * round, {0.0, -body, b.height}, {0, 1, 0}, 2.0 * body),
                               Block({-round, -body, 0.0}, {round, body, b.height})));
    for (const double side : {-1.0, 1.0}) { // Slots, so that the unit can be moved a little
        const double reach = 0.2 * b.hole;
        const double x = 0.5 * side * b.bolts;
        housing = Without(housing, Fused(Rod(b.hole, -1.0, b.foot + 1.0, {x - reach, 0.0}),
                                         Fused(Rod(b.hole, -1.0, b.foot + 1.0, {x + reach, 0.0}),
                                               Block({x - reach, -0.5 * b.hole, -1.0}, {x + reach, 0.5 * b.hole, b.foot + 1.0}))));
    }
    const kernel::Plane3 lying{{0.0, 0.0, b.height}, {0.0, -1.0, 0.0}, {1.0, 0.0, 0.0}};
    const auto lay = [&](const Made& part) { return part ? kernel::PlaceOnFrame(part.value, lying) : part; };
    return Together({Without(housing, lay(SeatOf(insert, 0.0))), lay(InsertBearing(insert, 0.0))});
}

Made FlangeUnit(const Insert& insert, const Flange& f) {
    const double e = 0.5 * f.bolts;
    const double hub = 1.2 * insert.size.outer;
    std::vector<Vec2> holes;
    Made plate;
    if (f.width <= 0.0) { // Square with round corners
        const double r = 0.5 * (f.length - f.bolts);
        holes = {{e, e}, {-e, e}, {-e, -e}, {e, -e}};
        const double h = 0.5 * f.length;
        plate = parts::Raised({{-e, -h}, {e, -h}, {e, -e}, {h, -e}, {h, e}, {e, e}, {e, h}, {-e, h}, {-e, e}, {-h, e}, {-h, -e}, {-e, -e}}, 0.0, f.plate);
        for (const auto& at : holes) {
            plate = Fused(plate, Rod(2.0 * r, 0.0, f.plate, at));
        }
    } else { // Tangents from the round middle to the round ends
        const double large = 0.5 * f.width;
        const double end = 0.5 * (f.length - f.bolts);
        holes = {{e, 0.0}, {-e, 0.0}};
        const double angle = std::acos((large - end) / e);
        const Vec2 a{large * std::cos(angle), large * std::sin(angle)};
        const Vec2 b{e + end * std::cos(angle), end * std::sin(angle)};
        plate = parts::Raised({{-a.u, -a.v}, {a.u, -a.v}, {b.u, -b.v}, {b.u, b.v}, {a.u, a.v}, {-a.u, a.v}, {-b.u, b.v}, {-b.u, -b.v}}, 0.0, f.plate);
        plate = Fused(plate, Rod(f.width, 0.0, f.plate));
        for (const auto& at : holes) {
            plate = Fused(plate, Rod(2.0 * end, 0.0, f.plate, at));
        }
    }
    const auto housing = Without(Drilled(Fused(plate, Rod(std::min(hub, f.width > 0.0 ? f.width : f.length), 0.0, f.hub)), holes, f.hole), SeatOf(insert, f.middle));
    return Together({housing, InsertBearing(insert, f.middle)});
}

} // namespace spark3d::generators::bearings
