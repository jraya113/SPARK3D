#pragma once

#include "spark3d/kernel/weld_beads.hpp"

#include <array>
#include <vector>

namespace spark3d::kernel {

/// Fills a hole or a slot in the first part, down to the second one. `first` has a wall of the hole.
/// A depth of 0 fills it to the top.
[[nodiscard]] Result<WeldBead> MakePlugBead(const WeldFaces& first, const WeldFaces& second, double depth, double mostGap);

/// A bead on top of two edges that lie beside each other, half on each part.
struct CapBead {
    double width = 8.0;
    double height = 2.0;
    double mostGap = 0.0;
    bool allAround = false;
    WeldSpans spans{};
};
[[nodiscard]] Result<WeldBead> MakeCapBead(const WeldFaces& first, const WeldFaces& second, const CapBead& bead);

/// Fills the groove beside a round bar or a rounded edge that touches a flat face or another bar. The depth counts
/// from the outside of the bar towards the root. 0 fills half of its radius.
[[nodiscard]] Result<WeldBead> MakeFlareBead(const WeldFaces& first, const WeldFaces& second, double depth, double mostGap, bool bothSides);

/// Welds that melt the parts where they lie on each other, without filler: spots, and seams along lines.
struct FusedBead {
    std::vector<Vec3> spots;
    std::vector<std::array<Vec3, 2>> lines;
    Vec3 through{0.0, 0.0, 1.0}; // The direction across the parts
    double width = 6.0;          // Of a spot or a seam
    double depth = 0.0;          // Into each part. 0 takes half of its thickness
    double mostGap = 0.5;
};
/// The bead takes the place of the material that it melts, so that nothing counts twice.
[[nodiscard]] Result<GrooveWeld> MakeFusedBead(const Shape& first, const Shape& second, const FusedBead& bead);

} // namespace spark3d::kernel
