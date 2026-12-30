#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <vector>

namespace spark3d::generators {

/// The numbers are stored in saved documents, so append new heads and never reorder them.
enum class BoltHead {
    Hex,         // ISO 4014 and 4017, or ASME B18.2.1
    Socket,      // ISO 4762, or ASME B18.3
    Countersunk, // ISO 10642, or ASME B18.3. Flush with the face
};

/// A screw with the parts that go with it. All sizes are in mm, for inch screws too.
struct BoltSize {
    double diameter = 0.0;
    double pitch = 0.0;
    double clearance = 0.0; // Hole that lets the screw through, ISO 273 medium or ASME B18.2.8 normal
    double hexWidth = 0.0;  // Across the flats, of the head, and of the nut without a nutWidth
    double hexHeight = 0.0;
    double nutHeight = 0.0; // ISO 4032, or ASME B18.2.2
    double washerInner = 0.0; // ISO 7089, or the narrow series of ASME B18.21.1
    double washerOuter = 0.0;
    double washerThickness = 0.0;
    double socketDiameter = 0.0; // The head is as high as the screw is wide.
    double socketKey = 0.0;
    double sinkDiameter = 0.0;
    double sinkKey = 0.0; // 0 where the standard has no such screw
    double sinkAngle = 90.0;
    double nutWidth = 0.0; // Across the flats, where the nut is not as wide as the head
    bool inch = false;
};
[[nodiscard]] const std::vector<BoltSize>& BoltSizes(); // M3 to M30, then 1/4 to 1 inch UNC
[[nodiscard]] const BoltSize* FindBoltSize(double diameter);

/// "M8", or "1/4-20 UNC".
[[nodiscard]] std::string BoltThreadName(const BoltSize& size);

/// The shortest standard length that is not below `atLeast`, in mm. 0 when there is none.
[[nodiscard]] double StandardBoltLength(const BoltSize& size, double atLeast);
/// "35", or "1-1/2 in".
[[nodiscard]] std::string BoltLengthText(const BoltSize& size, double length);

/// Hole that is drilled before a thread is cut.
[[nodiscard]] inline double TapDrill(const BoltSize& size) {
    return size.diameter - size.pitch;
}

/// The edge of a countersunk head is not sharp: this much of it is straight.
[[nodiscard]] inline double SinkRim(const BoltSize& size) {
    return 0.04 * size.diameter;
}

/// The head stands on Z = 0 and the shank points down. A countersunk head ends at Z = 0. The thread
/// is cut only with `modeledThread`.
[[nodiscard]] kernel::Result<kernel::Shape> MakeBolt(const BoltSize& size, BoltHead head, double length, bool modeledThread = false);
/// Both stand on Z = 0.
[[nodiscard]] kernel::Result<kernel::Shape> MakeNut(const BoltSize& size, bool modeledThread = false);
[[nodiscard]] kernel::Result<kernel::Shape> MakeWasher(const BoltSize& size);

/// How much of a screw with this length has a thread, from its tip: ISO 888 and ISO 4762, or ASME B18.2.1 and
/// B18.3. The same as the length for a short one.
[[nodiscard]] double ThreadLength(double diameter, double length, bool inch, bool socketHead);

/// Strength classes of ISO 898-1. For inch screws they stand for SAE J429 grade 5, grade 8, and
/// ASTM A574 in this order.
enum class BoltClass { C8_8, C10_9, C12_9 };
struct BoltStrength {
    double stressArea = 0.0; // mm2
    double proofLoad = 0.0;  // N
    double preload = 0.0;    // N, at 75 % of the proof load
    double torque = 0.0;     // N m to reach the preload, with a friction factor of 0.2
};
[[nodiscard]] BoltStrength StrengthOf(const BoltSize& size, BoltClass grade);

} // namespace spark3d::generators
