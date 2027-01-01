#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <vector>

namespace spark3d::generators {

using kernel::Result;
using kernel::Shape;

/// The numbers are stored in saved documents, so append new kinds and never reorder them.
enum class GearKind {
    Cylindrical, // Spur or helical, two outer gears
    Internal,    // A gear inside a ring gear
    Rack,        // A gear on a straight rack
    Bevel,       // Straight teeth, axes that cross
    Worm,        // A worm and its wheel, axes at a right angle
};

/// A gear and the one that it runs with. Sizes are in mm and angles in degrees.
struct GearSpec {
    GearKind kind = GearKind::Cylindrical;
    double module = 2.0;       // Of the teeth at a right angle to them. For a worm, along its axis
    int teeth = 20;            // The threads of a worm
    int matingTeeth = 40;      // Of the ring gear or the wheel. For a rack, its number of teeth
    double pressureAngle = 20.0;
    double helixAngle = 0.0;   // Positive is right-handed on the first gear
    double width = 20.0;
    double shift = 0.0;        // Profile shift, as a share of the module
    double matingShift = 0.0;
    double backlash = 0.0;     // Between the two gears along the pitch circle
    double shaftAngle = 90.0;  // Bevel gears only
    double wormDiameter = 0.0; // Pitch diameter of a worm. 0 is ten modules
    double wormLength = 0.0;   // 0 is long enough for the wheel
    double rim = 0.0;          // Material outside the teeth of a ring gear, or below those of a rack. 0 is 3 modules
};

/// The hole and the hub in the middle of a gear.
struct GearBody {
    double bore = 0.0; // 0 leaves the gear solid
    double hubDiameter = 0.0;
    double hubLength = 0.0; // Beyond the width of the gear
    bool keyway = false;    // After DIN 6885, for the size of the bore

    bool operator==(const GearBody&) const = default;
};

/// What follows from a GearSpec.
struct GearFacts {
    double pitchDiameter = 0.0;
    double tipDiameter = 0.0;
    double rootDiameter = 0.0;
    double matingPitchDiameter = 0.0;
    double matingTipDiameter = 0.0;
    double matingRootDiameter = 0.0;
    double centerDistance = 0.0; // For bevel gears, from the pitch circle to the point where the axes cross
    double ratio = 0.0;
    double contactRatio = 0.0; // Teeth in contact on average. 0 when it is not computed
    bool undercut = false;       // The first gear has weakened tooth roots
    bool matingUndercut = false;
};
/// Fails with the reason when the gears cannot be made or cannot run together.
[[nodiscard]] Result<GearFacts> DescribeGears(const GearSpec& spec);

/// Around the Z axis from Z = 0, with its teeth ready for the mating gear. That one lies on the +X
/// side, but a ring gear lies around the first one. A bevel gear stands with its small end up.
[[nodiscard]] Result<Shape> MakeGear(const GearSpec& spec, const GearBody& body = {});
/// In mesh with the gear of MakeGear.
[[nodiscard]] Result<Shape> MakeMatingGear(const GearSpec& spec, const GearBody& body = {});

/// The teeth of one gear in its plane, as one closed loop around the origin. There is the middle of a
/// gap on the X axis. `addendum` and `dedendum` are shares of the module.
struct ToothSpec {
    double module = 2.0; // At a right angle to the teeth
    int teeth = 20;
    double pressureAngle = 20.0;
    double helixAngle = 0.0;
    double shift = 0.0;
    double thinner = 0.0; // How much thinner each tooth is, for the backlash
    double addendum = 1.0;
    double dedendum = 1.25;
};
[[nodiscard]] Result<std::vector<kernel::ProfileCurve>> ToothOutline(const ToothSpec& spec);

} // namespace spark3d::generators
