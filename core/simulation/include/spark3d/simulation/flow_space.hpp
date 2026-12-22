#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::simulation {

/// The faces of one opening through which the fluid comes in or goes out.
struct FlowOpening {
    int loadId = 0;
    std::vector<int> faceIndices; // Faces of the body, as in FaceInfo::index
};

enum class FlowBoundary {
    Wall,     // The fluid sticks to it
    Opening,  // Of the load `loadId`
    Upwind,   // Side of the box around a body where the wind comes in
    Downwind, // Where it goes out
    Side,     // The fluid slides along it
};

/// The space that the fluid fills, as a solid.
struct FlowSpace {
    struct Face {
        FlowBoundary kind = FlowBoundary::Wall;
        int loadId = 0;
    };
    kernel::Shape shape;
    std::vector<Face> faces; // For each face of `shape`, by its index
    bool around = false;
    /// Around a body: its length along the wind, and the larger of its two sizes across it, in mm.
    double length = 0.0;
    double width = 0.0;
};

/// A box of fluid with the body cut out of it, large enough not to squeeze the flow.
[[nodiscard]] kernel::Result<FlowSpace> SpaceAround(const kernel::Shape& body, const kernel::Vec3& wind);

/// The hollow inside the body, closed at the holes in the faces of the openings. When those faces
/// have no holes, the body itself is taken as the fluid.
[[nodiscard]] kernel::Result<FlowSpace> SpaceInside(const kernel::Shape& body, const std::vector<FlowOpening>& openings);

} // namespace spark3d::simulation
