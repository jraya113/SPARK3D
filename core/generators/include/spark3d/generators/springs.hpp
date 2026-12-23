#pragma once

#include "spark3d/kernel/kernel_types.hpp"

namespace spark3d::generators {

/// The numbers are stored in saved documents, so append new entries and never reorder them.
enum class SpringKind { Compression, Extension, Torsion, Disc };
enum class SpringEnds { Open, Closed, ClosedAndGround }; // Of a compression spring
enum class SpringMaterial { Steel, Stainless };

/// Sizes in mm. Every spring stands on Z = 0 and lies around the Z axis.
struct SpringSpec {
    SpringKind kind = SpringKind::Compression;
    SpringEnds ends = SpringEnds::ClosedAndGround;
    SpringMaterial material = SpringMaterial::Steel;
    double wire = 2.0;
    double outerDiameter = 20.0;
    double coils = 8.0;      // The ones that act as a spring, without the closed ends
    double length = 50.0;    // Of a compression spring without load
    double legLength = 20.0; // Of a torsion spring
    bool leftHanded = false;
    double innerDiameter = 10.2; // The last three are for a disc spring
    double thickness = 1.0;
    double discHeight = 1.6;     // Without load
};

struct SpringFacts {
    double length = 0.0;      // Without load. Of an extension spring, between the insides of its hooks
    double solidLength = 0.0; // Pressed together. 0 when it does not apply
    double pitch = 0.0;
    double totalCoils = 0.0;
    /// N per mm, for a torsion spring N mm per degree. 0 for a disc spring, which is not linear.
    double rate = 0.0;
    double fullLoad = 0.0;      // N at the solid length, or with a disc pressed flat. 0 when it does not apply
    double fullLoadStress = 0.0; // MPa in the wire then, with the factor of Wahl for its curve
};

/// A compression or disc spring between two parts.
struct PressedSpring {
    SpringSpec spec; // As it is there
    double force = 0.0; // N
    bool isLoose = false; // The gap is longer than the spring, which keeps its length
};
/// The spring in a gap of this length. Fails when it does not fit even pressed together.
[[nodiscard]] kernel::Result<PressedSpring> PressInto(const SpringSpec& free, double gap);

/// Fails with the reason when the spring cannot be made.
[[nodiscard]] kernel::Result<SpringFacts> DescribeSpring(const SpringSpec& spec);

[[nodiscard]] kernel::Result<kernel::Shape> MakeSpring(const SpringSpec& spec);

} // namespace spark3d::generators
