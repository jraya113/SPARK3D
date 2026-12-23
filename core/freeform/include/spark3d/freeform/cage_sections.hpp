#pragma once

#include "spark3d/freeform/cage.hpp"

#include <vector>

namespace spark3d::freeform {

// Forms that begin as a sketch. An outline is a wire of edges that join end to end, open or closed. The
// surface goes through the outline, and corners of it become sharp edges.

struct SectionOptions {
    int around = 8; // Faces along the outline, from 1 to 64. At least one for each side between corners
    int along = 2;  // Faces along the way of the outline, or between two sections of a loft, from 1 to 32
    bool closeEnds = true; // Puts faces over both ends of a closed outline, with a sharp edge around them
};

/// Pulls an outline straight along `way`.
[[nodiscard]] kernel::Result<Cage> FormFromExtrusion(const kernel::Shape& outline, const kernel::Vec3& way, const SectionOptions& options);
/// Turns an outline around an axis, by up to 360 degrees.
[[nodiscard]] kernel::Result<Cage> FormFromRevolution(const kernel::Shape& outline, const kernel::Axis3& axis, double degrees,
                                                      const SectionOptions& options);
/// Moves an outline along a path, and turns it with the path.
[[nodiscard]] kernel::Result<Cage> FormFromSweep(const kernel::Shape& outline, const kernel::Shape& path, const SectionOptions& options);
/// Goes from outline to outline, in their order. All must be closed, or all open.
[[nodiscard]] kernel::Result<Cage> FormFromLoft(const std::vector<kernel::Shape>& outlines, const SectionOptions& options);

} // namespace spark3d::freeform
