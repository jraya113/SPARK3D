#include "part_shapes.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::generators::parts {

using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;
using kernel::Vec3;

namespace {

constexpr double kPi = std::numbers::pi;

/// A chain of lines and arcs. Steps of no length are left out.
class Path {
public:
    explicit Path(Vec2 start) : first_(start), at_(start) {}
    Path& Line(Vec2 to) {
        if (std::hypot(to.u - at_.u, to.v - at_.v) > 1.0e-6) {
            curves_.push_back({SketchCurveKind::Line, {at_, to}, 0.0});
            at_ = to;
        }
        return *this;
    }
    Path& Arc(Vec2 to, Vec2 center, bool counterClockwise) {
        curves_.push_back({SketchCurveKind::Arc,
                           counterClockwise ? std::vector<Vec2>{center, at_, to} : std::vector<Vec2>{center, to, at_},
                           0.0});
        at_ = to;
        return *this;
    }
    std::vector<ProfileCurve> Close() {
        Line(first_);
        return curves_;
    }

private:
    Vec2 first_;
    Vec2 at_;
    std::vector<ProfileCurve> curves_;
};

Made Fuse(const Made& a, const Made& b) {
    return Combine(a, b, BooleanOp::Fuse);
}
Made Cut(const Made& a, const Made& b) {
    return Combine(a, b, BooleanOp::Cut);
}
Made Cylinder(double diameter, double from, double to, Vec2 at = {}) {
    return KernelAdapter::MakeCylinder(0.5 * diameter, to - from, {{at.u, at.v, from}, {0.0, 0.0, 1.0}});
}
Made Box(Vec3 from, Vec3 to) {
    return KernelAdapter::MakeBox(to.x - from.x, to.y - from.y, to.z - from.z, from);
}
Made Bored(const Made& nut, double diameter, double height) {
    return Cut(nut, Cylinder(diameter, -1.0, height + 1.0));
}

/// The end of a thread is chamfered.
double Tip(double pitch) {
    return 0.6 * pitch;
}
/// From the axis at the lower end up the side of the shank to Z = `top`.
Path Shank(double diameter, double pitch, double length, double top = 0.0) {
    const double r = 0.5 * diameter;
    const double tip = Tip(pitch);
    Path path({0.0, -length});
    path.Line({r - tip, -length}).Line({r, -length + tip}).Line({r, top});
    return path;
}

/// Goes on from the edge of a head at (`radius`, `from`) over a round top to (`flat`, `to`) and the
/// axis.
void Dome(Path& path, double radius, double from, double flat, double to) {
    const double center = (flat * flat + to * to - radius * radius - from * from) / (2.0 * (to - from));
    path.Line({radius, from}).Arc({flat, to}, {0.0, center}, true).Line({0.0, to});
}

/// The recess for the tool, from Z = `top` down.
Made Recess(const Made& screw, const Drive& drive, double top) {
    const double floor = top - drive.depth;
    switch (drive.kind) {
    case Drive::Kind::None: break;
    case Drive::Kind::Hex: return Cut(screw, Hexagon(drive.size, floor, drive.depth + 1.0));
    case Drive::Kind::Slot:
        return Cut(screw, Box({-100.0, -0.5 * drive.size, floor}, {100.0, 0.5 * drive.size, top + 1.0}));
    case Drive::Kind::Cross: {
        const double wide = 0.5 * drive.size;
        const double thin = 0.13 * drive.size;
        const auto cross = Fuse(Box({-wide, -thin, floor}, {wide, thin, top}), Box({-thin, -wide, floor}, {thin, wide, top}));
        const auto cone = kernel::TurnPolygon({{0.0, floor}, {0.4 * wide, floor}, {wide, top}, {0.0, top}});
        return Cut(screw, Combine(cross, cone, BooleanOp::Common));
    }
    }
    return screw;
}

Made TooShort() {
    return Made::Failure("The part is too short");
}

} // namespace

Made Combine(const Made& a, const Made& b, BooleanOp op) {
    return !a || !b ? (a ? b : a) : KernelAdapter::Boolean(a.value, b.value, op);
}

Made Prism(int sides, double acrossFlats, double from, double height) {
    std::vector<Vec2> corners;
    for (int i = 0; i < sides; ++i) {
        const double angle = 2.0 * kPi / sides * i;
        const double radius = 0.5 * acrossFlats / std::cos(kPi / sides);
        corners.push_back({radius * std::cos(angle), radius * std::sin(angle)});
    }
    const auto face = KernelAdapter::MakePolygonFace(corners, {{0.0, 0.0, from}, {0, 0, 1}, {1, 0, 0}});
    return face ? KernelAdapter::Extrude(face.value, {0, 0, 1}, height) : face;
}

Made Hexagon(double acrossFlats, double from, double height) {
    return Prism(6, acrossFlats, from, height);
}

Made ChamferedPrism(int sides, double acrossFlats, double height, bool bothEnds) {
    const double flat = 0.475 * acrossFlats;
    const double wide = 0.52 * acrossFlats / std::cos(kPi / sides); // Beyond the corners
    const double drop = (wide - flat) * std::tan(kPi / 6.0);
    std::vector<Vec2> outline{{0.0, 0.0}, {bothEnds ? flat : wide, 0.0}};
    if (bothEnds) {
        outline.push_back({wide, drop});
    }
    outline.insert(outline.end(), {{wide, height - drop}, {flat, height}, {0.0, height}});
    return Combine(Prism(sides, acrossFlats, 0.0, height), kernel::TurnPolygon(outline), BooleanOp::Common);
}

Made ChamferedHexagon(double acrossFlats, double height, bool bothEnds) {
    return ChamferedPrism(6, acrossFlats, height, bothEnds);
}

Made HexScrew(double diameter, double pitch, double length, double acrossFlats, double height, double flange,
              double rim) {
    if (length <= 2.0 * Tip(pitch)) {
        return TooShort();
    }
    auto below = Shank(diameter, pitch, length);
    if (flange > 0.0) {
        const double inner = 0.5 * acrossFlats;
        below.Line({0.5 * flange, 0.0}).Line({0.5 * flange, rim});
        below.Line({inner, rim + (0.5 * flange - inner) * std::tan(kPi / 7.2)}); // 25 degrees
        below.Line({0.0, rim + (0.5 * flange - inner) * std::tan(kPi / 7.2)});
    } else {
        below.Line({0.0, 0.0});
    }
    return Fuse(ChamferedHexagon(acrossFlats, height, false), kernel::TurnOutline(below.Close()));
}

Made RoundScrew(double diameter, double pitch, double length, double headDiameter, double height, HeadForm form,
                const Drive& drive) {
    if (length <= 2.0 * Tip(pitch)) {
        return TooShort();
    }
    const double r = 0.5 * headDiameter;
    auto path = Shank(diameter, pitch, length);
    path.Line({r, 0.0});
    if (form == HeadForm::Dome) {
        const double inside = drive.kind == Drive::Kind::Hex ? 0.62 * drive.size : 0.0;
        Dome(path, r, 0.06 * height, inside, height);
    } else if (form == HeadForm::Pan) {
        const double edge = 0.5 * height;
        path.Line({r, height - edge}).Arc({r - edge, height}, {r - edge, height - edge}, true).Line({0.0, height});
    } else {
        const double edge = 0.05 * diameter;
        path.Line({r, height - edge}).Line({r - edge, height}).Line({0.0, height});
    }
    return Recess(kernel::TurnOutline(path.Close()), drive, height);
}

Made SunkScrew(double diameter, double pitch, double length, double headDiameter, double angle, const Drive& drive) {
    const double wide = 0.5 * headDiameter;
    const double rim = 0.03 * diameter; // The edge of the head is not sharp.
    const double cone = (wide - 0.5 * diameter) / std::tan(0.5 * angle * kPi / 180.0);
    if (length <= cone + rim + 2.0 * Tip(pitch)) {
        return TooShort();
    }
    auto path = Shank(diameter, pitch, length, -cone - rim);
    path.Line({wide, -rim}).Line({wide, 0.0}).Line({0.0, 0.0});
    return Recess(kernel::TurnOutline(path.Close()), drive, 0.0);
}

Made SetScrew(double diameter, double pitch, double length, SetPoint form, double point, double dog,
              const Drive& drive) {
    const double r = 0.5 * diameter;
    const double p = 0.5 * point;
    const double tip = Tip(pitch);
    Path path({0.0, form == SetPoint::Cup ? -length + p * std::tan(kPi / 6.0) : -length});
    path.Line({p, -length});
    double side = -length + r - p; // Where the full diameter starts
    if (form == SetPoint::Dog) {
        path.Line({p, -length + dog});
        side += dog;
    }
    if (side >= -tip - 1.0e-6) {
        return TooShort();
    }
    path.Line({r, side}).Line({r, -tip}).Line({r - tip, 0.0}).Line({0.0, 0.0});
    return Recess(kernel::TurnOutline(path.Close()), drive, 0.0);
}

Made ShoulderScrew(double shoulder, double length, double headDiameter, double height, double key, double thread,
                   double pitch, double threadLength) {
    auto path = Shank(thread, pitch, length + threadLength, -length);
    const double edge = 0.05 * shoulder;
    const double r = 0.5 * headDiameter;
    path.Line({0.5 * shoulder, -length}).Line({0.5 * shoulder, 0.0}).Line({r, 0.0}).Line({r, height - edge});
    path.Line({r - edge, height}).Line({0.0, height});
    return Recess(kernel::TurnOutline(path.Close()), {Drive::Kind::Hex, key, 0.6 * height}, height);
}

Made CarriageBolt(double diameter, double pitch, double length, double headDiameter, double height, double square,
                  double squareHeight) {
    if (length <= squareHeight + 2.0 * Tip(pitch)) {
        return TooShort();
    }
    auto path = Shank(diameter, pitch, length);
    path.Line({0.5 * headDiameter, 0.0});
    Dome(path, 0.5 * headDiameter, 0.08 * height, 0.0, height);
    const double half = 0.5 * square;
    return Fuse(kernel::TurnOutline(path.Close()), Box({-half, -half, -squareHeight}, {half, half, 0.0}));
}

Made LagScrew(double diameter, double length, double acrossFlats, double height) {
    const double r = 0.5 * diameter;
    if (length <= 2.0 * diameter) {
        return TooShort();
    }
    return Fuse(ChamferedHexagon(acrossFlats, height, false),
                kernel::TurnPolygon({{0.0, -length}, {r, -length + 1.5 * diameter}, {r, 0.0}, {0.0, 0.0}}));
}

Made EyeBolt(double diameter, double pitch, double length, double collar, double outer, double inner,
             double collarHeight, double height) {
    const Vec3 middle{0.0, 0.0, height - 0.5 * outer};
    const auto ring = KernelAdapter::MakeTorus(0.25 * (outer + inner), 0.25 * (outer - inner), {middle, {0.0, 1.0, 0.0}});
    const auto foot = Fuse(ring, Cylinder(collar, 0.0, collarHeight));
    const auto flat = Cut(foot, Box({-outer, -outer, -outer}, {outer, outer, 0.0}));
    return Fuse(flat, kernel::TurnOutline(Shank(diameter, pitch, length).Line({0.0, 0.0}).Close()));
}

Made ThreadedRod(double diameter, double pitch, double length) {
    const double tip = Tip(pitch);
    if (length <= 2.0 * tip) {
        return TooShort();
    }
    return kernel::TurnOutline(
        Shank(diameter, pitch, length, -tip).Line({0.5 * diameter - tip, 0.0}).Line({0.0, 0.0}).Close());
}

Made PlainNut(int sides, double diameter, double acrossFlats, double height) {
    return Bored(ChamferedPrism(sides, acrossFlats, height, sides == 6), diameter, height);
}

Made LockNut(double diameter, double acrossFlats, double height) {
    const double hexagon = 0.8 * height; // The ring with the insert stands above it.
    const double collar = 0.44 * acrossFlats;
    const auto ring = kernel::TurnPolygon({{0.0, 0.5 * hexagon}, {collar, 0.5 * hexagon}, {collar, 0.95 * height},
                                           {0.93 * collar, height}, {0.0, height}});
    return Bored(Fuse(ChamferedHexagon(acrossFlats, hexagon, true), ring), diameter, height);
}

Made CastleNut(double diameter, double acrossFlats, double height, double slotFloor, double slot) {
    auto nut = PlainNut(6, diameter, acrossFlats, height);
    for (int i = 0; i < 3 && nut; ++i) {
        const auto bar = Box({-acrossFlats, -0.5 * slot, slotFloor}, {acrossFlats, 0.5 * slot, height + 1.0});
        // Through the middles of the flats
        nut = Cut(nut, bar ? kernel::RotateShape(bar.value, {}, 30.0 + 60.0 * i) : bar);
    }
    return nut;
}

Made FlangeNut(double diameter, double acrossFlats, double height, double flange, double rim) {
    const double inner = 0.5 * acrossFlats;
    const double r = 0.5 * flange;
    const double top = rim + (r - inner) * std::tan(kPi / 7.2);
    const auto collar = kernel::TurnPolygon({{0.0, 0.0}, {r, 0.0}, {r, rim}, {inner, top}, {0.0, top}});
    return Bored(Fuse(ChamferedHexagon(acrossFlats, height, false), collar), diameter, height);
}

Made DomeNut(double diameter, double acrossFlats, double height, double hexHeight, double dome, double depth) {
    const double r = 0.5 * dome;
    Path path({0.0, 0.5 * hexHeight});
    path.Line({r, 0.5 * hexHeight});
    Dome(path, r, std::max(hexHeight, height - r), 0.0, height);
    return Cut(Fuse(ChamferedHexagon(acrossFlats, hexHeight, true), kernel::TurnOutline(path.Close())),
               Cylinder(diameter, -1.0, depth));
}

Made WingNut(double diameter, double foot, double top, double span, double height, double bossHeight,
             double thickness) {
    auto nut = kernel::TurnPolygon({{0.0, 0.0}, {0.5 * foot, 0.0}, {0.5 * top, bossHeight}, {0.0, bossHeight}});
    const double tip = 0.5 * span;
    const double wide = 0.35 * (tip - 0.5 * top); // How wide a wing is at its end
    for (const double side : {-1.0, 1.0}) {
        std::vector<Vec2> wing{{0.0, 0.1 * bossHeight}, {0.5 * foot, 0.1 * bossHeight}, {tip, 0.55 * height}};
        for (int i = 0; i <= 6; ++i) { // A round end
            const double angle = kPi / 6.0 * i;
            const double r = 0.5 * wide;
            wing.push_back({tip - r + r * std::cos(angle), height - r + r * std::sin(angle)});
        }
        wing.insert(wing.end(), {{0.5 * top, 0.9 * bossHeight}, {0.0, 0.9 * bossHeight}});
        const auto face = KernelAdapter::MakePolygonFace(wing, {{0.0, 0.5 * side * thickness, 0.0}, {0.0, -side, 0.0}, {side, 0.0, 0.0}});
        nut = Fuse(nut, face ? KernelAdapter::Extrude(face.value, {0.0, -side, 0.0}, thickness) : face);
    }
    return Bored(nut, diameter, height);
}

Made FlatWasher(double inner, double outer, double thickness) {
    return kernel::TurnPolygon({{0.5 * inner, 0.0}, {0.5 * outer, 0.0}, {0.5 * outer, thickness}, {0.5 * inner, thickness}});
}

Made SpringWasher(double inner, double width, double thickness) {
    const double outer = inner + 2.0 * width;
    const double gap = 0.4 * thickness;
    const double lean = 0.5 * thickness; // The ends are cut at an angle.
    const auto face = KernelAdapter::MakePolygonFace(
        {{-0.5 * gap - lean, -1.0e-2}, {0.5 * gap - lean, -1.0e-2}, {0.5 * gap + lean, thickness + 1.0e-2},
         {-0.5 * gap + lean, thickness + 1.0e-2}},
        {{0.0, 0.0, 0.0}, {0.0, -1.0, 0.0}, {1.0, 0.0, 0.0}});
    return Cut(FlatWasher(inner, outer, thickness), face ? KernelAdapter::Extrude(face.value, {0.0, -1.0, 0.0}, outer) : face);
}

Made TaperWasher(double inner, double width, double depth, double height, double slope) {
    const double half = 0.5 * depth;
    const auto face = KernelAdapter::MakePolygonFace(
        {{-half, 0.0}, {half, 0.0}, {half, height - slope * depth}, {-half, height}},
        {{-0.5 * width, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}});
    return Bored(face ? KernelAdapter::Extrude(face.value, {1.0, 0.0, 0.0}, width) : face, inner, height);
}

Made DowelPin(double diameter, double length, double chamfer) {
    const double r = 0.5 * diameter;
    const double in = r - chamfer * std::tan(kPi / 12.0); // 15 degrees
    return length <= 2.0 * chamfer ? TooShort()
                                   : kernel::TurnPolygon({{0.0, -length}, {in, -length}, {r, -length + chamfer},
                                                          {r, -chamfer}, {in, 0.0}, {0.0, 0.0}});
}

Made TaperPin(double top, double bottom, double length) {
    const double edge = 0.05 * std::min(top, bottom);
    if (bottom <= 0.3 * top || length <= 4.0 * edge) {
        return Made::Failure("The pin is too long for its diameter");
    }
    return kernel::TurnPolygon({{0.0, -length}, {0.5 * bottom - edge, -length}, {0.5 * bottom, -length + edge},
                                {0.5 * top, -edge}, {0.5 * top - edge, 0.0}, {0.0, 0.0}});
}

Made SlottedPin(double diameter, double wall, double length) {
    const double r = 0.5 * diameter;
    const double in = r - wall;
    const double open = 0.35; // Half of the slot, in radians
    const Vec2 a{std::cos(open), std::sin(open)};
    Path path({in * a.u, in * a.v});
    path.Line({r * a.u, r * a.v}).Arc({r * a.u, -r * a.v}, {}, true).Line({in * a.u, -in * a.v});
    path.Arc({in * a.u, in * a.v}, {}, false);
    auto tube = kernel::ExtrudeOutline(path.Close(), length);
    tube = tube ? kernel::TranslateShape(tube.value, {0.0, 0.0, -length}) : tube;
    const double chamfer = 0.6 * wall;
    return Combine(tube, kernel::TurnPolygon({{0.0, -length}, {r - 0.5 * chamfer, -length}, {r, -length + chamfer},
                                              {r, -chamfer}, {r - 0.5 * chamfer, 0.0}, {0.0, 0.0}}),
                   BooleanOp::Common);
}

Made CoiledPin(double diameter, double sheet, double length) {
    // Half circles around two centers in turn, each smaller than the one before.
    const double step = 0.55 * sheet;
    constexpr int kHalves = 5;
    Path path({0.5 * diameter, 0.0});
    const auto end = [&](int i, double thick) { // Where half circle i ends
        const double center = i % 2 == 0 ? 0.0 : -step;
        const double r = 0.5 * diameter - i * step - thick;
        return Vec2{center + (i % 2 == 0 ? -r : r), 0.0};
    };
    for (int i = 0; i < kHalves; ++i) {
        path.Arc(end(i, 0.0), {i % 2 == 0 ? 0.0 : -step, 0.0}, true);
    }
    path.Line(end(kHalves - 1, sheet));
    for (int i = kHalves - 1; i >= 0; --i) {
        const Vec2 to = i == 0 ? Vec2{0.5 * diameter - sheet, 0.0} : end(i - 1, sheet);
        path.Arc(to, {i % 2 == 0 ? 0.0 : -step, 0.0}, false);
    }
    const auto roll = kernel::ExtrudeOutline(path.Close(), length);
    return roll ? kernel::TranslateShape(roll.value, {0.0, 0.0, -length}) : roll;
}

Made ClevisPin(double diameter, double length, double head, double headHeight, double hole, double fromEnd,
               double chamfer) {
    const double r = 0.5 * diameter;
    const double least = hole > 0.0 ? (head > 0.0 ? 1.0 : 2.0) * (fromEnd + hole) : 2.5 * chamfer;
    if (length <= least) {
        return TooShort();
    }
    Path path({0.0, -length});
    path.Line({r - chamfer, -length}).Line({r, -length + chamfer});
    if (head > 0.0) {
        const double edge = 0.12 * headHeight;
        path.Line({r, 0.0}).Line({0.5 * head, 0.0}).Line({0.5 * head, headHeight - edge});
        path.Line({0.5 * head - edge, headHeight}).Line({0.0, headHeight});
    } else {
        path.Line({r, -chamfer}).Line({r - chamfer, 0.0}).Line({0.0, 0.0});
    }
    auto pin = kernel::TurnOutline(path.Close());
    if (hole > 0.0) {
        for (const double z : head > 0.0 ? std::vector<double>{-length + fromEnd} : std::vector<double>{-length + fromEnd, -fromEnd}) {
            pin = Cut(pin, KernelAdapter::MakeCylinder(0.5 * hole, 2.0 * diameter, {{-diameter, 0.0, z}, {1.0, 0.0, 0.0}}));
        }
    }
    return pin;
}

Made CotterPin(double wire, double length, double eyeWidth, double eyeLength, double extra) {
    const double thick = 0.5 * wire;
    const double leg = 0.27 * wire; // The legs do not quite touch.
    const double r = 0.5 * (eyeWidth - thick);
    const double middle = eyeLength - 0.5 * thick - r;
    std::vector<Vec3> points;
    for (int i = 0; i <= 8; ++i) {
        points.push_back({leg, 0.0, -length * (1.0 - i / 8.0)});
    }
    for (int i = 0; i <= 12; ++i) {
        const double angle = kPi * (-0.2 + 1.4 * i / 12.0);
        points.push_back({r * std::cos(angle), 0.0, middle + r * std::sin(angle)});
    }
    for (int i = 0; i <= 8; ++i) {
        points.push_back({-leg, 0.0, -(length + 0.5 * extra) * i / 8.0});
    }
    return kernel::MakeRoundWire(points, thick);
}

Made ShaftRing(double inner, double thickness, double lug, double width, double hole) {
    const double r = 0.5 * inner;
    const double narrow = 0.55 * width; // The ring gets thinner towards its ends.
    const double outer = r + 0.5 * (width + narrow);
    const double gap = 0.12 * inner;
    const double middle = r + 0.45 * lug;
    const double side = 0.5 * gap + 0.5 * lug;
    auto ring = Cylinder(2.0 * outer, 0.0, thickness, {0.0, -0.5 * (width - narrow)});
    const Vec2 at{side, std::sqrt(std::max(0.0, middle * middle - side * side))};
    for (const double x : {-1.0, 1.0}) {
        ring = Fuse(ring, Cylinder(1.1 * lug, 0.0, thickness, {x * at.u, at.v}));
    }
    ring = Cut(ring, Cylinder(inner, -1.0, thickness + 1.0));
    ring = Cut(ring, Box({-0.5 * gap, 0.0, -1.0}, {0.5 * gap, 3.0 * outer, thickness + 1.0}));
    for (const double x : {-1.0, 1.0}) {
        ring = Cut(ring, Cylinder(hole, -1.0, thickness + 1.0, {x * at.u, at.v}));
    }
    return ring;
}

Made BoreRing(double outer, double thickness, double lug, double width, double hole) {
    const double r = 0.5 * outer;
    const double narrow = 0.55 * width;
    const double gap = 0.12 * outer;
    const double middle = r - 0.45 * lug;
    const double side = 0.5 * gap + 0.5 * lug;
    const auto disc = Cylinder(outer, 0.0, thickness);
    auto ring = Cut(disc, Cylinder(outer - width - narrow, -1.0, thickness + 1.0, {0.0, 0.5 * (width - narrow)}));
    const Vec2 at{side, std::sqrt(std::max(0.0, middle * middle - side * side))};
    for (const double x : {-1.0, 1.0}) {
        const auto ear = Combine(disc, Cylinder(1.1 * lug, 0.0, thickness, {x * at.u, at.v}), BooleanOp::Common);
        ring = Fuse(ring, ear);
    }
    ring = Cut(ring, Box({-0.5 * gap, 0.0, -1.0}, {0.5 * gap, outer, thickness + 1.0}));
    for (const double x : {-1.0, 1.0}) {
        ring = Cut(ring, Cylinder(hole, -1.0, thickness + 1.0, {x * at.u, at.v}));
    }
    return ring;
}

Made EClip(double groove, double outer, double thickness, double opening) {
    auto clip = Cut(Cylinder(outer, 0.0, thickness), Cylinder(groove, -1.0, thickness + 1.0));
    clip = Cut(clip, Box({-0.5 * opening, -outer, -1.0}, {0.5 * opening, 0.0, thickness + 1.0}));
    const double relief = 0.25 * (0.88 * outer - groove);
    for (const double angle : {kPi / 6.0, kPi * 5.0 / 6.0}) { // Between the three teeth
        const double at = 0.5 * groove + 0.5 * relief;
        clip = Cut(clip, Cylinder(3.0 * relief, -1.0, thickness + 1.0, {at * std::cos(angle), at * std::sin(angle)}));
    }
    return clip;
}

Made RoundRivet(double diameter, double length, double headDiameter, double height) {
    Path path({0.0, -length});
    path.Line({0.5 * diameter, -length}).Line({0.5 * diameter, 0.0}).Line({0.5 * headDiameter, 0.0});
    Dome(path, 0.5 * headDiameter, 0.05 * height, 0.0, height);
    return kernel::TurnOutline(path.Close());
}

Made SunkRivet(double diameter, double length, double headDiameter) {
    return SunkScrew(diameter, 0.0, length, headDiameter, 90.0, {});
}

Made BlindRivet(double diameter, double length, double headDiameter, double height, double mandrel) {
    const double r = 0.5 * diameter;
    const double pin = 0.5 * mandrel;
    const double knob = 0.7 * diameter; // The head of the mandrel, below the body
    Path path({0.0, -length - knob});
    path.Line({0.6 * r, -length - knob}).Line({0.95 * r, -length}).Line({r, -length}).Line({r, 0.0});
    path.Line({0.5 * headDiameter, 0.0}).Line({0.5 * headDiameter, 0.35 * height}).Line({r, height});
    path.Line({pin, height}).Line({pin, height + 6.0 * diameter}).Line({0.0, height + 6.0 * diameter});
    return kernel::TurnOutline(path.Close());
}

} // namespace spark3d::generators::parts
