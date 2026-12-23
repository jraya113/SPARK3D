#pragma once

#include "vectors.hpp"

#include "spark3d/connect/connect_faces.hpp"

#include <array>
#include <vector>

namespace spark3d::connect {

/// How many directions an outline is measured in.
inline constexpr int kDirections = 32;

/// Where an arm starts.
struct Terminal {
    Vec3 center{}; // On a flat face, or on the axis of a round one
    Vec3 out{};
    Vec3 xDir{};
    std::vector<Vec3> outline;  // Around the foot, in order
    std::vector<Vec3> border;   // The whole edge of the foot, counter-clockwise as seen from outside
    std::vector<Vec3> sharp;    // Its corners, when all of its sides are straight
    std::array<Vec3, 4> corners{};
    bool isRectangle = false;   // Then `corners` are those of the foot, or else of a square within it
    double reach = 0.0;    // The radius of a circle with the same area
    double depth = 0.0;    // From the center to the outside of a round part, or 0
    double height = 0.0;   // Of a round part, along xDir
};

/// `towards` is where a round face should be left. It has no effect on flat ones.
[[nodiscard]] kernel::Result<Terminal> MakeTerminal(const FaceToConnect& face, const Vec3& towards);

/// The middle of the face, or of the axis of a round one.
[[nodiscard]] kernel::Result<Vec3> MiddleOf(const FaceToConnect& face);

} // namespace spark3d::connect
