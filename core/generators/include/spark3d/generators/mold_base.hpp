#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <vector>

namespace spark3d::generators {

/// Sides of the plates of a mold base, in mm.
struct MoldBaseSize {
    double width = 0.0;
    double length = 0.0; // Never less than the width
};
/// Common sizes that makers of mold bases offer. The thickness of the plates, the guides and the screws
/// differ between makers, so MoldBaseSpec and the rules in mold_base.cpp choose those.
[[nodiscard]] const std::vector<MoldBaseSize>& MoldBaseSizes();

/// An ejector pin that the core has already.
struct MoldPin {
    kernel::Vec3 at{}; // Only across the way the mold opens
    double diameter = 0.0;
    double behind = 0.0; // How far its head stands out behind the core
};

/// Plates, guides and screws around the two halves of a mold. The guide pillars and spacer blocks stand
/// beside the halves along the width of the base.
struct MoldBaseSpec {
    kernel::Vec3 pull{0.0, 0.0, 1.0}; // From the core to the cavity, along an axis of the model
    double width = 0.0;               // 0 takes the smallest of MoldBaseSizes that fits
    double length = 0.0;
    bool turned = false;       // The width runs along the second axis across `pull`, not the first
    double clampPlate = 25.0;  // Thickness of the plates at both ends
    double overhang = 20.0;    // Of these plates on two sides, for the clamps of the machine
    double supportPlate = 35.0;
    double retainerPlate = 15.0; // Holds the heads of the pins
    double ejectorPlate = 20.0;
    double stroke = 0.0; // How far the pins can push. 0 is enough for the part. With pins their length sets it
    double locatingRing = 100.0; // Diameter, 0 for none
    std::vector<MoldPin> pins;
};

struct MoldBasePart {
    std::string name;
    kernel::Shape shape;
};
struct MoldBase {
    std::vector<MoldBasePart> parts;
    double width = 0.0;
    double length = 0.0;
    double height = 0.0; // Of the closed mold
    double stroke = 0.0;
};

/// The halves need a flat parting line and the same outline, and may be shown apart. They go through the
/// two plates that hold them.
[[nodiscard]] kernel::Result<MoldBase> MakeMoldBase(
    const kernel::Shape& core, const kernel::Shape& cavity, const MoldBaseSpec& spec);

} // namespace spark3d::generators
