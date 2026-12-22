#pragma once

#include "spark3d/kernel/kernel_types.hpp"

namespace spark3d::kernel {

struct HelixSpec {
    Axis3 axis{};
    double pitch = 5.0;        // Rise per turn. Negative runs against the axis
    double turns = 5.0;
    double taperDegrees = 0.0; // Positive widens the coil along the way
    bool leftHanded = false;
};
/// Winds flat profile faces around an axis that lies beside them.
[[nodiscard]] Result<Shape> SweepHelix(const Shape& faces, const HelixSpec& helix);

struct ThreadCut {
    int faceIndex = 0;    // A cylinder: the wall of a hole, or a shaft
    double pitch = 1.0;
    double length = 10.0; // From one end of the face
    bool fromFarEnd = false;
    bool leftHanded = false;
};
/// Cuts a 60 degree screw thread into a round face. `groove` is set to the shape that was cut away.
[[nodiscard]] Result<Shape> CutThread(const Shape& body, const ThreadCut& thread,
                                      TopologyHistory* history = nullptr, Shape* groove = nullptr);

/// The material that raises profile faces above a face of the body by `depth`, or with `engrave`,
/// that sinks them into it. The face may be curved. Of two places where the profile meets the
/// face, the one nearer to it counts, or the one that its normal points to.
[[nodiscard]] Result<Shape> MakeEmboss(
    const Shape& faces, const Shape& body, int faceIndex, double depth, bool engrave);

} // namespace spark3d::kernel
