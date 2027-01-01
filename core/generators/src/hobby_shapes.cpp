#include "hobby_shapes.hpp"

#include "shape_tools.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numbers>
#include <numeric>
#include <vector>

namespace spark3d::generators::parts {

namespace {

using kernel::Vec2;
using kernel::Vec3;

/// A box around the Z axis that stands on Z = 0, with all its edges rounded.
Made RoundedBox(double length, double width, double height, double radius) {
    const auto box = Block({-0.5 * length, -0.5 * width, 0.0}, {0.5 * length, 0.5 * width, height});
    if (!box) {
        return box;
    }
    std::vector<int> edges(kernel::KernelAdapter::EnumerateEdges(box.value).size());
    std::iota(edges.begin(), edges.end(), 0);
    return kernel::KernelAdapter::FilletEdges(box.value, edges, std::min(radius, 0.4 * std::min({length, width, height})));
}

std::vector<Vec2> SquareOf(double spacing) {
    const double at = 0.5 * spacing;
    return {{at, at}, {-at, at}, {-at, -at}, {at, -at}};
}

/// A circuit board with a chip and a row of sockets on it. `height` is that of all together.
Made CircuitBoard(double length, double width, double height, const std::vector<Vec2>& holes, double hole) {
    const double plate = std::min(1.6, 0.4 * height);
    const double chip = 0.35 * std::min(length, width);
    const double top = plate + 0.5 * (height - plate);
    auto made = Block({-0.5 * length, -0.5 * width, 0.0}, {0.5 * length, 0.5 * width, plate});
    made = Fused(made, Block({-0.15 * length - 0.5 * chip, -0.5 * chip, 0.5 * plate}, {-0.15 * length + 0.5 * chip, 0.5 * chip, top}));
    made = Fused(made, Block({0.3 * length, -0.22 * width, 0.5 * plate}, {0.48 * length, 0.22 * width, height}));
    return Drilled(made, holes, hole);
}

/// A round shaft along X with a flat side up.
Made FlatShaft(double diameter, double from, double length) {
    const auto shaft = RodAlong(diameter, {from, 0.0, 0.0}, {1.0, 0.0, 0.0}, length);
    return Without(shaft, Block({from + 0.1 * length, -diameter, 0.33 * diameter}, {from + length + 1.0, diameter, diameter}));
}

/// Across a blade that points along X, at `radius` from the middle and around the height `middle`.
Made BladeSection(double radius, double chord, double angle, double middle) {
    constexpr std::array<std::array<double, 2>, 6> kForm{{{-0.5, -0.01}, {0.2, -0.03}, {0.5, -0.01}, {0.5, 0.02}, {0.2, 0.08}, {-0.5, 0.015}}};
    std::vector<Vec3> corners;
    std::transform(kForm.begin(), kForm.end(), std::back_inserter(corners), [&](const auto& p) {
        const double along = p[0] * chord;
        const double up = p[1] * chord;
        return Vec3{radius, along * std::cos(angle) - up * std::sin(angle), middle + along * std::sin(angle) + up * std::cos(angle)};
    });
    return kernel::KernelAdapter::MakeWireFromPoints(corners, true);
}

} // namespace

Made HobbyPropeller(const hobby::Propeller& propeller) {
    constexpr double kMmPerInch = 25.4;
    const double radius = 0.5 * kMmPerInch * propeller.diameterIn;
    const double pitch = kMmPerInch * propeller.pitchIn;
    const double widest = propeller.bladeMm.value_or(0.22 * radius);
    const double hub = propeller.hubMm.value_or(0.07 * radius);
    const double hubRadius = 0.5 * propeller.shaftMm + std::max(2.5, 0.035 * radius);
    struct Place {
        double at;    // Share of the radius
        double chord; // Share of the widest place
    };
    std::vector<kernel::Shape> sections;
    for (const Place& place : {Place{0.0, 0.5}, Place{0.25, 0.8}, Place{0.5, 1.0}, Place{0.75, 0.85}, Place{1.0, 0.35}}) {
        const double chord = place.chord * widest;
        const double from = 0.6 * hubRadius;
        const double tip = std::sqrt(radius * radius - 0.25 * chord * chord); // Its corners go around with the full radius.
        const double r = from + place.at * (tip - from);
        const double angle = std::min(std::atan(pitch / (2.0 * std::numbers::pi * r)), 0.6); // Steeper near the hub, up to a point
        const auto section = BladeSection(r, chord, angle, 0.5 * hub);
        if (!section) {
            return section;
        }
        sections.push_back(section.value);
    }
    const auto blade = kernel::KernelAdapter::Loft(sections);
    if (!blade) {
        return blade;
    }
    Made made = Rod(2.0 * hubRadius, 0.0, hub);
    for (int i = 0; i < propeller.blades; ++i) {
        made = Fused(made, kernel::RotateShape(blade.value, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}, 360.0 * i / propeller.blades));
    }
    return Drilled(made, {{0.0, 0.0}}, propeller.shaftMm);
}

Made HobbyTube(const hobby::Tube& tube, double length) {
    return Without(Rod(tube.outsideMm, 0.0, length), Rod(tube.insideMm, -1.0, length + 1.0));
}

Made HobbyMotor(const hobby::Motor& motor) {
    const double r = 0.5 * motor.diameterMm;
    const double body = motor.lengthHasShaft ? 0.62 * motor.lengthMm : motor.lengthMm;
    const double edge = 0.08 * r;
    // The foot with the coils stands still. The bell around them turns and leaves a gap above the foot.
    auto made = kernel::TurnPolygon({{0.0, 0.0},
                                     {0.84 * r, 0.0},
                                     {0.84 * r, 0.16 * body},
                                     {0.7 * r, 0.16 * body},
                                     {0.7 * r, 0.24 * body},
                                     {r, 0.24 * body},
                                     {r, body - edge},
                                     {r - edge, body},
                                     {0.0, body}});
    if (motor.mountCircleMm && motor.mountScrewMm) {
        const auto at = SquareOf(*motor.mountCircleMm * std::sqrt(0.5));
        std::vector<Made> holes;
        std::transform(at.begin(), at.end(), std::back_inserter(holes), [&](const Vec2& p) { return Rod(*motor.mountScrewMm, -1.0, 0.14 * body, p); });
        made = Without(made, Together(holes));
    }
    const double shaft = motor.shaftMm.value_or(motor.diameterMm < 22.0 ? 1.5 : 5.0);
    const double end = motor.lengthHasShaft ? motor.lengthMm : body + motor.shaftLengthMm.value_or(3.5 * shaft);
    return Fused(made, Rod(shaft, 0.5 * body, end));
}

Made HobbyGearMotor(const hobby::GearMotor& motor) {
    const double w = 0.5 * motor.widthMm;
    const double h = 0.5 * motor.heightMm;
    const Vec3 along{1.0, 0.0, 0.0};
    const double rest = motor.lengthMm - motor.gearboxMm;
    const auto gearbox = motor.isRound ? RodAlong(motor.widthMm, {-motor.gearboxMm, 0.0, 0.0}, along, motor.gearboxMm)
                                       : Block({-motor.gearboxMm, -w, -h}, {0.0, w, h});
    auto coils = RodAlong(motor.isRound ? 0.96 * motor.widthMm : 2.0 * std::max(w, h), {-motor.lengthMm, 0.0, 0.0}, along, rest + 0.5);
    if (!motor.isRound) { // Small ones are round with two flat sides.
        coils = Combine(coils, Block({-motor.lengthMm - 1.0, -w, -h}, {1.0, w, h}), kernel::BooleanOp::Common);
    }
    return Fused(Fused(gearbox, coils), FlatShaft(motor.shaftMm, -1.0, motor.shaftLengthMm + 1.0));
}

EarPattern EarsOf(hobby::ServoEars ears) {
    switch (ears) {
    case hobby::ServoEars::Micro: return {32.2, 27.8, 0.0, 2.0};
    case hobby::ServoEars::Standard: return {55.0, 49.5, 10.0, 4.4};
    case hobby::ServoEars::None: break;
    }
    return {};
}

Made HobbyServo(const hobby::Servo& servo) {
    const double length = servo.size.length;
    const double half = 0.5 * servo.size.width;
    const double height = servo.size.height.value_or(1.5 * length);
    const double top = 0.88 * height; // Of the case. The rest is the round part under the shaft.
    const double from = -half;        // The shaft is as far from this end as from the sides.
    const double middle = from + 0.5 * length;
    auto made = Fused(Block({from, -half, 0.0}, {from + length, half, top}), Rod(1.9 * half, 0.5 * top, height));
    if (servo.ears != hobby::ServoEars::None) {
        const auto ears = EarsOf(servo.ears);
        const double foot = (servo.ears == hobby::ServoEars::Micro ? 0.56 : 0.74) * height;
        auto plate = Block({middle - 0.5 * ears.length, -0.94 * half, foot}, {middle + 0.5 * ears.length, 0.94 * half, foot + 2.5});
        std::vector<Vec2> holes;
        for (const double x : {middle - 0.5 * ears.apart, middle + 0.5 * ears.apart}) {
            if (ears.across > 0.0) {
                holes.push_back({x, -0.5 * ears.across});
                holes.push_back({x, 0.5 * ears.across});
            } else {
                holes.push_back({x, 0.0});
            }
        }
        made = Fused(made, Drilled(plate, holes, ears.hole));
    }
    const double shaft = servo.size.width > 15.0 ? 6.0 : 4.8;
    return Fused(made, Rod(shaft, 0.5 * top, height + 0.65 * shaft));
}

Made HobbySpeedController(const hobby::SpeedController& controller) {
    const double height = controller.size.height.value_or(8.0);
    if (controller.holeSpacingMm) {
        return CircuitBoard(controller.size.length, controller.size.width, height, SquareOf(*controller.holeSpacingMm), controller.holeMm.value_or(3.0));
    }
    return RoundedBox(controller.size.length, controller.size.width, height, 0.25 * height); // In its shrink tube
}

Made HobbyBattery(const hobby::Battery& battery) {
    const double height = battery.size.height.value_or(battery.size.width);
    if (!battery.isRound) {
        return RoundedBox(battery.size.length, battery.size.width, height, 0.1 * std::min(battery.size.width, height));
    }
    const double r = 0.5 * battery.size.width;
    const double button = 1.0;
    const double all = battery.size.length;
    return kernel::TurnPolygon({{0.0, 0.0}, {r, 0.0}, {r, all - button}, {0.4 * r, all - button}, {0.4 * r, all}, {0.0, all}});
}

Made HobbyPlug(const hobby::PowerPlug& plug) {
    const double deep = plug.size.length;
    const double wide = 0.5 * plug.size.width;
    const double high = plug.size.height.value_or(8.0);
    const double body = 0.6 * wide;
    const double thick = 0.68 * high;
    const double slope = 0.4 * thick; // Two corners are cut off, so that it fits only one way round.
    const double low = 0.5 * (high - thick);
    const auto face = kernel::KernelAdapter::MakePolygonFace(
        {{-body, low}, {body, low}, {body, low + thick - slope}, {body - slope, low + thick}, {-body + slope, low + thick}, {-body, low + thick - slope}},
        {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}});
    if (!face) {
        return face;
    }
    auto made = kernel::KernelAdapter::Extrude(face.value, {1.0, 0.0, 0.0}, deep);
    made = Fused(made, Block({0.35 * deep, -wide, 0.0}, {0.35 * deep + 2.5, wide, high}));
    const double apart = 0.45 * body;
    const auto socket = [&](double y) { return RodAlong(0.42 * thick, {deep - 8.0, y, 0.5 * high}, {1.0, 0.0, 0.0}, 9.0); };
    return Without(made, Together({socket(-apart), socket(apart)}));
}

Made HobbyBoard(const hobby::Board& board) {
    const double length = board.size.length;
    const double width = board.size.width;
    const double height = board.size.height.value_or(3.5);
    switch (board.form) {
    case hobby::BoardForm::Bare:
        return CircuitBoard(length, width, height, board.holeSpacingMm ? SquareOf(*board.holeSpacingMm) : std::vector<Vec2>{}, board.holeMm.value_or(3.0));
    case hobby::BoardForm::Case: return RoundedBox(length, width, height, 1.5);
    case hobby::BoardForm::RoundCase: {
        const double r = 0.5 * width;
        const double edge = 0.15 * std::min(length, width);
        return kernel::TurnPolygon({{0.0, 0.0}, {r, 0.0}, {r, length - edge}, {r - edge, length}, {0.0, length}});
    }
    case hobby::BoardForm::Camera: {
        const double back = 0.55 * length;
        const auto body = Block({0.0, -0.5 * width, 0.0}, {back, 0.5 * width, height});
        return Fused(body, RodAlong(0.8 * std::min(width, height), {0.5 * back, 0.0, 0.5 * height}, {1.0, 0.0, 0.0}, length - 0.5 * back));
    }
    }
    return Made::Failure("This form is not known");
}

} // namespace spark3d::generators::parts
