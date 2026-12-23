#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace spark3d::inspection {

/// The surface of a body in triangles. Their corners run counter-clockwise, seen from outside.
struct Surface {
    std::vector<std::array<float, 3>> points;
    std::vector<std::array<std::uint32_t, 3>> triangles;
};

/// The same surface with large triangles divided. There are at most about `most` of them.
[[nodiscard]] Surface Divide(const Surface& mesh, std::size_t most = 300000);

/// How a mold that opens along the pull direction releases a spot of the surface.
enum class Release {
    Cavity,   // Comes off the half that opens along the pull direction
    Core,     // Comes off the other half
    Shallow,  // Comes off, but with less than the wanted angle
    Undercut, // Something is in the way on both sides
};

struct DraftCheck {
    Surface surface; // With triangles that are small enough to color one by one
    std::vector<Release> release;           // By triangle
    std::array<double, 4> areas{};          // By Release, in mm^2
    [[nodiscard]] double Area(Release r) const { return areas[static_cast<std::size_t>(r)]; }
};
/// `pull` has any length but zero. `leastDegrees` is the angle a wall should have to it.
[[nodiscard]] kernel::Result<DraftCheck> CheckDraft(
    const Surface& mesh, const kernel::Vec3& pull, double leastDegrees);

struct ThicknessCheck {
    Surface surface; // With triangles that are small enough to color one by one
    std::vector<double> thickness; // By triangle, straight through the wall
    std::vector<double> areas;     // By triangle
    double least = 0.0;
    double most = 0.0;
    /// The part of the surface, from 0 to 1, where the wall is thinner or thicker than a limit.
    [[nodiscard]] double ShareBelow(double limit) const;
    [[nodiscard]] double ShareAbove(double limit) const;
};
[[nodiscard]] kernel::Result<ThicknessCheck> CheckThickness(const Surface& mesh);

/// How a spot of the surface comes out of a 3D printer.
enum class Printing {
    Good,
    Bed,      // Lies on the print bed
    Steep,    // Just within the limit
    Overhang, // Needs support below it
};

struct OverhangCheck {
    Surface surface; // With triangles that are small enough to color one by one
    std::vector<Printing> printing; // By triangle
    std::array<double, 4> areas{};  // By Printing, in mm^2
    double support = 0.0;           // mm^3 between the overhangs and what is below them
    double height = 0.0;            // mm, of the part as it stands
    [[nodiscard]] double Area(Printing p) const { return areas[static_cast<std::size_t>(p)]; }
};
/// `up` has any length but zero. Walls that lean over further than `mostDegrees` from upright need support.
[[nodiscard]] kernel::Result<OverhangCheck> CheckOverhang(const Surface& mesh, const kernel::Vec3& up, double mostDegrees);

struct PrintPlace {
    kernel::Vec3 up{};
    double support = 0.0; // mm^3
    double bed = 0.0;     // mm^2
    double height = 0.0;  // mm
};
/// The ways to put the part on one of its flat sides, best first: little support, then a firm stand, then low.
[[nodiscard]] std::vector<PrintPlace> RankPrintPlaces(const Surface& mesh, double mostDegrees, std::size_t most = 6);

} // namespace spark3d::inspection
