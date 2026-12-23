#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/sweep_law.hpp"

#include <vector>

namespace spark3d::kernel {

// Further ways to extrude, sweep and loft the profiles of solid_features.hpp.

/// On which side of a line a thin wall stands.
enum class WallSide {
    Outside, // Around a closed line, or left of an open one
    Inside,
    Middle,
};
/// The flat face that a wall of this thickness along every loop of `faces` stands on.
[[nodiscard]] Result<Shape> WallAroundFaces(const Shape& faces, double thickness, WallSide side);
/// The same for a sketch with one open line.
[[nodiscard]] Result<Shape> WallAlongLine(
    const std::vector<ProfileCurve>& curves, const Plane3& plane, double thickness, WallSide side);

struct SweepSpec {
    double twistDegrees = 0.0; // Over the whole path. Positive turns like a right-hand screw
    double taperDegrees = 0.0; // Positive makes the profile smaller along the path
    Shape rail;                // A wire that says which way the profile faces
    bool scaleToRail = false;  // The profile also grows and shrinks with the distance to the rail
    SweepLaw law{};            // Size and twist along the path, in place of the numbers above
};
/// Moves flat faces along a wire. They turn with it.
[[nodiscard]] Result<Shape> SweepFacesWith(const Shape& faces, const Shape& path, const SweepSpec& spec);

/// A flat face that a loft begins or ends at.
struct LoftEnd {
    Shape body; // Null for an end at a sketch
    int face = -1;
};
struct LoftSpec {
    std::vector<Shape> rails; // Wires that touch every section. The sides follow them
    /// How strongly the sides leave the first section, and reach the last one, at a right angle to it.
    /// At a point, they are flat there instead, like a dome. 0 leaves the ends free.
    double startWeight = 0.0;
    double endWeight = 0.0;
    Vec3 startNormal{0.0, 0.0, 1.0}; // Of the planes of the first and the last section
    Vec3 endNormal{0.0, 0.0, 1.0};
    /// With a weight, the sides leave these faces as a continuation of the faces around them, not at a right angle.
    LoftEnd startFace{};
    LoftEnd endFace{};
    bool matched = false; // MatchSections divided the sections, so their sides join in order
};
/// The outline of a flat face, as a section.
[[nodiscard]] Result<Shape> SectionOfFace(const LoftEnd& end);
/// A smooth solid through sections, each a profile with one loop. The first and the last can be points.
[[nodiscard]] Result<Shape> LoftSectionsWith(const std::vector<Shape>& sections, const LoftSpec& spec);

} // namespace spark3d::kernel
