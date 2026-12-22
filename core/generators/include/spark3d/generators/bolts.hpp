#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::generators {

/// The numbers are stored in saved documents, so append new heads and never reorder them.
enum class BoltHead {
    Hex,         // ISO 4014 and 4017
    Socket,      // ISO 4762
    Countersunk, // ISO 10642, flush with the face
};

/// A metric screw with the parts that go with it. All sizes are in mm.
struct BoltSize {
    double diameter = 0.0;
    double pitch = 0.0;
    double clearance = 0.0; // Hole that lets the screw through, ISO 273 medium
    double hexWidth = 0.0;  // Across the flats, of the head and of the nut
    double hexHeight = 0.0;
    double nutHeight = 0.0; // ISO 4032
    double washerInner = 0.0; // ISO 7089
    double washerOuter = 0.0;
    double washerThickness = 0.0;
    double socketDiameter = 0.0; // The head is as high as the screw is wide.
    double socketKey = 0.0;
    double sinkDiameter = 0.0;
    double sinkKey = 0.0; // 0 where the standard has no such screw
};
[[nodiscard]] const std::vector<BoltSize>& BoltSizes(); // M3 to M30
[[nodiscard]] const BoltSize* FindBoltSize(double diameter);

/// The shortest standard length that is not below `atLeast`. 0 when there is none.
[[nodiscard]] double StandardBoltLength(double atLeast);

/// Hole that is drilled before a thread is cut.
[[nodiscard]] inline double TapDrill(const BoltSize& size) {
    return size.diameter - size.pitch;
}

/// The head stands on Z = 0 and the shank points down. A countersunk head ends at Z = 0. The thread
/// is not modeled.
[[nodiscard]] kernel::Result<kernel::Shape> MakeBolt(const BoltSize& size, BoltHead head, double length);
/// Both stand on Z = 0.
[[nodiscard]] kernel::Result<kernel::Shape> MakeNut(const BoltSize& size);
[[nodiscard]] kernel::Result<kernel::Shape> MakeWasher(const BoltSize& size);

/// Strength classes of ISO 898-1.
enum class BoltClass { C8_8, C10_9, C12_9 };
struct BoltStrength {
    double stressArea = 0.0; // mm2
    double proofLoad = 0.0;  // N
    double preload = 0.0;    // N, at 75 % of the proof load
    double torque = 0.0;     // N m to reach the preload, with a friction factor of 0.2
};
[[nodiscard]] BoltStrength StrengthOf(const BoltSize& size, BoltClass grade);

} // namespace spark3d::generators
