#include "spark3d/generators/bolts.hpp"

#include "library_tables.hpp"
#include "modeled_threads.hpp"
#include "part_shapes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"

#include <algorithm>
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
using parts::ChamferedHexagon;
using parts::Combine;
using parts::Hexagon;
using parts::Made;

constexpr double kInch = 25.4;

/// The row of the library for a coarse inch thread, or for a part that goes on it.
const LibrarySize& InchRow(const char* family, double diameter, bool threaded) {
    const auto& sizes = FindLibraryFamily(family)->sizes;
    return *std::find_if(sizes.begin(), sizes.end(), [&](const auto& size) {
        return std::abs(size.values.front() - diameter) < 1.0e-6 && (!threaded || size.name.ends_with("UNC"));
    });
}

BoltSize InchSize(double inches, double clearance) {
    const double d = inches * kInch;
    // Behind the diameter and the pitch come the numbers of each table.
    const auto& hex = InchRow("asme-b18.2.1-hex", d, true).values;
    const auto& nut = InchRow("asme-b18.2.2-hex", d, true).values;
    const auto& washer = InchRow("asme-b18.21.1-sae", d, false).values;
    const auto& socket = InchRow("asme-b18.3-socket", d, true).values;
    const auto& flat = InchRow("asme-b18.3-flat", d, true).values;
    BoltSize size;
    size.diameter = d;
    size.pitch = hex[1];
    size.clearance = clearance * kInch;
    size.hexWidth = hex[2];
    size.hexHeight = hex[3];
    size.nutHeight = nut[3];
    size.nutWidth = nut[2];
    size.washerInner = washer[1];
    size.washerOuter = washer[2];
    size.washerThickness = washer[3];
    size.socketDiameter = socket[2];
    size.socketKey = socket[4];
    size.sinkDiameter = flat[2];
    size.sinkKey = flat[3];
    size.sinkAngle = 82.0;
    size.inch = true;
    return size;
}

std::vector<BoltSize> WithInchSizes(std::vector<BoltSize> sizes) {
    // Diameter and clearance hole. The standard has no hole for 9/16.
    static constexpr std::array<std::array<double, 2>, 9> kInchSizes{{{0.25, 0.281}, {0.3125, 0.344}, {0.375, 0.406},
                                                                      {0.4375, 0.469}, {0.5, 0.562}, {0.625, 0.688},
                                                                      {0.75, 0.812}, {0.875, 0.938}, {1.0, 1.094}}};
    for (const auto& [diameter, clearance] : kInchSizes) {
        sizes.push_back(InchSize(diameter, clearance));
    }
    return sizes;
}

} // namespace

const std::vector<BoltSize>& BoltSizes() {
    static const std::vector<BoltSize> kSizes = WithInchSizes({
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
    });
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

std::string BoltThreadName(const BoltSize& size) {
    if (size.inch) {
        return InchRow("asme-b18.2.1-hex", size.diameter, true).name;
    }
    return "M" + BoltLengthText(size, size.diameter);
}

std::string BoltLengthText(const BoltSize& size, double length) {
    if (size.inch) {
        return LibraryLengthText(*FindLibraryFamily("asme-b18.2.1-hex"), length / kInch);
    }
    const auto tenths = std::lround(length * 10.0);
    return std::to_string(tenths / 10) + (tenths % 10 == 0 ? "" : "." + std::to_string(std::abs(tenths % 10)));
}

double StandardBoltLength(const BoltSize& size, double atLeast) {
    if (size.inch) {
        const auto usual = tables::UsualLengths(std::max(0.5, atLeast / kInch), 12.0, true);
        return usual.empty() ? 0.0 : usual.front() * kInch;
    }
    static constexpr std::array kLengths{6,  8,  10, 12, 16, 20, 25,  30,  35,  40,  45,  50,  55,  60,  65,  70,
                                         80, 90, 100, 110, 120, 130, 140, 150, 160, 180, 200, 220, 240, 260, 280, 300};
    for (const int length : kLengths) {
        if (length >= atLeast - 1.0e-6) {
            return length;
        }
    }
    return 0.0;
}

namespace {

Made PlainBolt(const BoltSize& size, BoltHead head, double length) {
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
        const double rim = SinkRim(size);
        const double wide = 0.5 * size.sinkDiameter;
        const double cone = (wide - radius) / std::tan(0.5 * size.sinkAngle * std::numbers::pi / 180.0);
        if (length <= cone + rim + 2.0 * tip) {
            return Made::Failure("The bolt is too short for its head");
        }
        shank.insert(shank.end(), {{radius, -cone - rim}, {wide, -rim}, {wide, 0.0}, {0.0, 0.0}});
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

} // namespace

Result<Shape> MakeBolt(const BoltSize& size, BoltHead head, double length, bool modeledThread) {
    const auto bolt = PlainBolt(size, head, length);
    return bolt && modeledThread
               ? CutShankThread(bolt.value, {size.diameter, size.pitch, ThreadLength(size.diameter, length, size.inch, head != BoltHead::Hex) - 0.6 * size.pitch, size.inch})
               : bolt;
}

Result<Shape> MakeNut(const BoltSize& size, bool modeledThread) {
    const double hole = modeledThread ? CoreOfNut(size.diameter, size.pitch) : size.diameter;
    const auto nut = Combine(ChamferedHexagon(size.nutWidth > 0.0 ? size.nutWidth : size.hexWidth, size.nutHeight, true),
                             KernelAdapter::MakeCylinder(0.5 * hole, size.nutHeight + 2.0, {{0, 0, -1.0}, {0, 0, 1}}), BooleanOp::Cut);
    return nut && modeledThread ? CutNutThread(nut.value, {size.diameter, size.pitch, 0.0, size.inch}) : nut;
}

Result<Shape> MakeWasher(const BoltSize& size) {
    const double inner = 0.5 * size.washerInner;
    const double outer = 0.5 * size.washerOuter;
    return kernel::TurnPolygon(
        {{inner, 0.0}, {outer, 0.0}, {outer, size.washerThickness}, {inner, size.washerThickness}});
}

double ThreadLength(double diameter, double length, bool inch, bool socketHead) {
    const double wanted = inch ? 2.0 * diameter + (socketHead || length > 6.0 * kInch ? 0.5 : 0.25) * kInch
                          : socketHead ? 2.0 * diameter + 12.0
                                       : 2.0 * diameter + (length <= 125.0 ? 6.0 : length <= 200.0 ? 12.0 : 25.0);
    return std::min(wanted, length);
}

BoltStrength StrengthOf(const BoltSize& size, BoltClass grade) {
    BoltStrength out;
    out.stressArea = 0.25 * std::numbers::pi * std::pow(size.diameter - (size.inch ? 0.9743 : 0.9382) * size.pitch, 2.0);
    // Proof stress in MPa. Class 8.8 is a little stronger above M16. Those of inch screws are 85, 120, and
    // 140 or 135 ksi, for sizes up to 1 inch.
    constexpr double kKsi = 6.894757;
    const double inchProof = grade == BoltClass::C12_9   ? (size.diameter > 0.5 * kInch + 1.0e-6 ? 135.0 : 140.0)
                             : grade == BoltClass::C10_9 ? 120.0
                                                         : 85.0;
    const double proof = size.inch ? inchProof * kKsi
                         : grade == BoltClass::C12_9 ? 970.0
                         : grade == BoltClass::C10_9 ? 830.0
                         : size.diameter > 16.0 ? 600.0
                                                : 580.0;
    out.proofLoad = proof * out.stressArea;
    out.preload = 0.75 * out.proofLoad;
    out.torque = 0.2 * out.preload * size.diameter / 1000.0;
    return out;
}

} // namespace spark3d::generators
