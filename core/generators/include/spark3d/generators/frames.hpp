#pragma once

#include "spark3d/generators/profiles.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::generators {

/// The line that one member of a frame follows. An arc makes a bent member.
struct FrameLine {
    kernel::Vec3 from{};
    kernel::Vec3 to{};
    /// Where the height of the section points, as far as the line allows it.
    kernel::Vec3 up{0.0, 0.0, 1.0};
    bool arc = false;
    kernel::Vec3 center{}; // Arcs only
    kernel::Vec3 axis{};   // The arc runs counter-clockwise around it
};

/// What happens where two members meet. Saved documents hold the numbers.
enum class FrameCorner {
    Miter,       // Both are cut at half the angle
    FirstRuns,   // The member that comes first runs through, the other ends at its side
    SecondRuns,
    None,        // Every member ends where its line ends
};

struct FrameSpec {
    ProfileFamily family = ProfileFamily::SquareTube;
    ProfileSize size;
    FrameCorner corner = FrameCorner::Miter;
    double turnDegrees = 0.0; // Of the section, around the line
    int alignU = 0;           // -1, 0 or 1: the side of the section that lies on the line
    int alignV = 0;
    double gap = 0.0; // Between members, for the weld
};

struct FrameMember {
    kernel::Shape shape;
    double length = 0.0; // From tip to tip
};

/// One solid for each line, in the same order. Lines that meet at their ends form a corner. A line
/// that ends on the side of another one stops at that member.
[[nodiscard]] kernel::Result<std::vector<FrameMember>> MakeFrame(
    const std::vector<FrameLine>& lines, const FrameSpec& spec);

/// The length of a straight member and the angles of its ends, measured on the solid itself.
struct MemberFacts {
    double length = 0.0;
    double startAngle = 0.0; // How far each end is off a square cut, in degrees
    double endAngle = 0.0;
};
[[nodiscard]] MemberFacts MeasureMember(const kernel::Shape& member, const kernel::Vec3& along);

} // namespace spark3d::generators
