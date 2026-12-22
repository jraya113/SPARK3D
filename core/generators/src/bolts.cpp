#include "spark3d/generators/bolts.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"

#include <array>
#include <cmath>
#include <numbers>

namespace spark3d::generators {

namespace {

using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Result;
using kernel::Shape;
using kernel::Vec2;
using Made = Result<Shape>;

/// A hexagonal prism from Z = `from` upwards.
Made Hexagon(double acrossFlats, double from, double height) {
    std::vector<Vec2> corners;
    for (int i = 0; i < 6; ++i) {
        const double angle = std::numbers::pi / 3.0 * i;
        const double radius = acrossFlats / std::sqrt(3.0);
        corners.push_back({radius * std::cos(angle), radius * std::sin(angle)});
    }
    const auto face = KernelAdapter::MakePolygonFace(corners, {{0.0, 0.0, from}, {0, 0, 1}, {1, 0, 0}});
    return face ? KernelAdapter::Extrude(face.value, {0, 0, 1}, height) : face;
}

Made Combine(const Made& a, const Made& b, BooleanOp op) {
    return !a || !b ? (a ? b : a) : KernelAdapter::Boolean(a.value, b.value, op);
}

/// A hexagon whose corners are turned off at 30 degrees, at the top and with `bothEnds` below too.
Made ChamferedHexagon(double acrossFlats, double height, bool bothEnds) {
    const double flat = 0.475 * acrossFlats;
    const double wide = 0.6 * acrossFlats; // Beyond the corners
    const double drop = (wide - flat) * std::tan(std::numbers::pi / 6.0);
    std::vector<Vec2> outline{{0.0, 0.0}, {bothEnds ? flat : wide, 0.0}};
    if (bothEnds) {
        outline.push_back({wide, drop});
    }
    outline.insert(outline.end(), {{wide, height - drop}, {flat, height}, {0.0, height}});
    return Combine(Hexagon(acrossFlats, 0.0, height), kernel::TurnPolygon(outline), BooleanOp::Common);
}

} // namespace

const std::vector<BoltSize>& BoltSizes() {
    static const std::vector<BoltSize> kSizes{
        {3, 0.5, 3.4, 5.5, 2, 2.4, 3.2, 7, 0.5, 5.5, 2.5, 6.72, 2},
        {4, 0.7, 4.5, 7, 2.8, 3.2, 4.3, 9, 0.8, 7, 3, 8.96, 2.5},
        {5, 0.8, 5.5, 8, 3.5, 4.7, 5.3, 10, 1, 8.5, 4, 11.2, 3},
        {6, 1, 6.6, 10, 4, 5.2, 6.4, 12, 1.6, 10, 5, 13.44, 4},
        {8, 1.25, 9, 13, 5.3, 6.8, 8.4, 16, 1.6, 13, 6, 17.92, 5},
        {10, 1.5, 11, 16, 6.4, 8.4, 10.5, 20, 2, 16, 8, 22.4, 6},
        {12, 1.75, 13.5, 18, 7.5, 10.8, 13, 24, 2.5, 18, 10, 26.88, 8},
        {14, 2, 15.5, 21, 8.8, 12.8, 15, 28, 2.5, 21, 12, 30.8, 10},
        {16, 2, 17.5, 24, 10, 14.8, 17, 30, 3, 24, 14, 33.6, 10},
        {20, 2.5, 22, 30, 12.5, 18, 21, 37, 3, 30, 17, 40.32, 12},
        {24, 3, 26, 36, 15, 21.5, 25, 44, 4, 36, 19, 0, 0},
        {30, 3.5, 33, 46, 18.7, 25.6, 31, 56, 4, 45, 22, 0, 0},
    };
    return kSizes;
}

const BoltSize* FindBoltSize(double diameter) {
    for (const auto& size : BoltSizes()) {
        if (std::abs(size.diameter - diameter) < 1.0e-6) {
            return &size;
        }
    }
    return nullptr;
}

double StandardBoltLength(double atLeast) {
    static constexpr std::array kLengths{6,  8,  10, 12, 16, 20, 25,  30,  35,  40,  45,  50,  55,  60,  65,  70,
                                         80, 90, 100, 110, 120, 130, 140, 150, 160, 180, 200, 220, 240, 260, 280, 300};
    for (const int length : kLengths) {
        if (length >= atLeast - 1.0e-6) {
            return length;
        }
    }
    return 0.0;
}

Result<Shape> MakeBolt(const BoltSize& size, BoltHead head, double length) {
    const double radius = 0.5 * size.diameter;
    const double tip = 0.6 * size.pitch; // Chamfer at the end of the thread
    if (length <= 2.0 * tip) {
        return Made::Failure("The bolt is too short");
    }
    std::vector<Vec2> shank{{0.0, -length}, {radius - tip, -length}, {radius, -length + tip}};
    if (head == BoltHead::Countersunk) {
        if (size.sinkKey <= 0.0) {
            return Made::Failure("There is no standard countersunk screw in this size");
        }
        const double rim = 0.04 * size.diameter; // The edge of the head is not sharp.
        const double wide = 0.5 * size.sinkDiameter;
        if (length <= wide - radius + rim + 2.0 * tip) {
            return Made::Failure("The bolt is too short for its head");
        }
        shank.insert(shank.end(), {{radius, radius - wide - rim}, {wide, -rim}, {wide, 0.0}, {0.0, 0.0}});
        return Combine(kernel::TurnPolygon(shank), Hexagon(size.sinkKey, -0.35 * size.diameter, size.diameter),
                       BooleanOp::Cut);
    }
    if (head == BoltHead::Hex) {
        shank.insert(shank.end(), {{radius, 0.0}, {0.0, 0.0}});
        return Combine(ChamferedHexagon(size.hexWidth, size.hexHeight, false), kernel::TurnPolygon(shank),
                       BooleanOp::Fuse);
    }
    const double wide = 0.5 * size.socketDiameter;
    const double edge = 0.05 * size.diameter;
    shank.insert(shank.end(), {{radius, 0.0}, {wide, 0.0}, {wide, size.diameter - edge},
                               {wide - edge, size.diameter}, {0.0, size.diameter}});
    return Combine(kernel::TurnPolygon(shank), Hexagon(size.socketKey, 0.5 * size.diameter, size.diameter),
                   BooleanOp::Cut);
}

Result<Shape> MakeNut(const BoltSize& size) {
    return Combine(ChamferedHexagon(size.hexWidth, size.nutHeight, true),
                   KernelAdapter::MakeCylinder(0.5 * size.diameter, size.nutHeight + 2.0, {{0, 0, -1.0}, {0, 0, 1}}),
                   BooleanOp::Cut);
}

Result<Shape> MakeWasher(const BoltSize& size) {
    const double inner = 0.5 * size.washerInner;
    const double outer = 0.5 * size.washerOuter;
    return kernel::TurnPolygon(
        {{inner, 0.0}, {outer, 0.0}, {outer, size.washerThickness}, {inner, size.washerThickness}});
}

BoltStrength StrengthOf(const BoltSize& size, BoltClass grade) {
    BoltStrength out;
    out.stressArea = 0.25 * std::numbers::pi * std::pow(size.diameter - 0.9382 * size.pitch, 2.0);
    // Proof stress in MPa. Class 8.8 is a little stronger above M16.
    const double proof = grade == BoltClass::C12_9 ? 970.0
                         : grade == BoltClass::C10_9 ? 830.0
                         : size.diameter > 16.0 ? 600.0
                                                : 580.0;
    out.proofLoad = proof * out.stressArea;
    out.preload = 0.75 * out.proofLoad;
    out.torque = 0.2 * out.preload * size.diameter / 1000.0;
    return out;
}

} // namespace spark3d::generators
