#pragma once

#include "spark3d/generators/gears.hpp"
#include "spark3d/kernel/kernel_types.hpp"

namespace spark3d::generators {

/// The numbers are stored in saved documents, so append and never reorder.
enum class CamKind { Disc,       // The follower moves away from the axis
                     Linear,     // A plate that slides along X
                     Cylinder }; // A groove around a drum moves the follower along the axis
/// How the follower gets from one end to the other.
enum class CamMotion { Cycloidal,    // No jerk at the ends. For fast cams
                       Harmonic,     // Smooth, with a small step in the acceleration at the ends
                       Polynomial,   // 3-4-5: no step, and gentler than cycloidal
                       Parabolic,    // Constant acceleration, the smallest one that is possible
                       Uniform };    // Constant speed, except for a short start and stop

/// Sizes are in mm and angles in degrees. What is left of the 360 degrees is the rest at the bottom.
struct CamSpec {
    CamKind kind = CamKind::Disc;
    CamMotion motion = CamMotion::Cycloidal;
    double base = 25.0;   // Radius of the base circle. Of a plate, its lowest height. Of a drum, its radius
    double lift = 10.0;
    double rise = 120.0;
    double hold = 60.0;   // At the top
    double fall = 120.0;
    double roller = 5.0;  // Radius of the follower's roller
    double offset = 0.0;  // Of the follower beside the axis. Discs only
    double width = 12.0;  // Of the disc or the plate. Of a drum, its height, and the groove is in the middle
    double length = 200.0; // Of a plate, for one full cycle
    double depth = 6.0;   // Of the groove of a drum
};

struct CamFacts {
    double largestPressureAngle = 0.0; // Degrees. More than 30 makes a sliding follower jam
    double smallestCurve = 0.0;        // Radius of the way of the roller where it bends outwards. 0 when it never does
    bool undercut = false;             // The roller cuts away a part of the motion
};
[[nodiscard]] kernel::Result<CamFacts> DescribeCam(const CamSpec& spec);

/// The distance that the follower has moved at this angle of the cam.
[[nodiscard]] double CamLift(const CamSpec& spec, double degrees);

/// Around the Z axis from Z = 0. The follower stands at the bottom on the +X side, and the cam turns clockwise.
[[nodiscard]] kernel::Result<kernel::Shape> MakeCam(const CamSpec& spec, const GearBody& body = {});

} // namespace spark3d::generators
