#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

// Many small shapes, spread over a face, that can grow or shrink on the way across it. Saved documents
// store the numbers of these choices, so append new ones.

enum class PatternObject {
    Dome,
    Cylinder,
    Box,
    Hexagon, // Its size is the distance between two sides
    Cone,    // Blunt, 40 % as wide at its narrow end
};
enum class PatternLayout {
    Rectangular,
    Triangular, // Each has six neighbors
    Honeycomb,  // Each has three neighbors
    Rings,
    Spokes,
};
/// Which way the size changes.
enum class PatternGrowth {
    Across, // Along the rows
    Upward, // From row to row
    Outward, // From the middle
};
enum class PatternResult {
    Raise,
    Cut,
    Separate, // The objects alone
};

struct FacePattern {
    PatternObject object = PatternObject::Cylinder;
    PatternLayout layout = PatternLayout::Triangular;
    PatternGrowth growth = PatternGrowth::Across;
    PatternResult result = PatternResult::Cut;
    double startSize = 2.0;
    double endSize = 4.0;
    double spread = 1.0;  // Above 1, the change comes late. Below 1, it comes early
    double spacing = 5.0; // Between neighbors
    double rowSpacing = 0.0; // Rectangular and rings. 0 takes `spacing`
    int spokes = 12;
    double turnDeg = 0.0;
    double height = 1.0;   // Or the depth. A cut with 0 goes through everything
    double margin = 1.0;   // Free along the border of the face
    bool whole = true;     // Leaves out objects that would cross the border
    bool parallel = false; // All look the same way, instead of straight out of a curved face
    double shiftU = 0.0;
    double shiftV = 0.0;
};

/// Where an object sits.
struct PatternSpot {
    Vec3 at{};
    Vec3 out{}; // Away from the body
    Vec3 along{}; // Along the rows
    double size = 0.0;
};

/// More objects would take minutes to cut.
inline constexpr int kMostPatternSpots = 3000;

[[nodiscard]] Result<std::vector<PatternSpot>> PlanFacePattern(const Shape& body, int face, const FacePattern& pattern);

[[nodiscard]] Result<Shape> MakeFacePattern(const Shape& body, int face, const FacePattern& pattern);

} // namespace spark3d::kernel
