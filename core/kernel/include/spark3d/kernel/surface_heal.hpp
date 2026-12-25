#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

enum class FaultKind {
    OpenEdge,  // Belongs to one face only
    SmallEdge, // Shorter than the limit
    Sliver,    // A face that is narrower than the limit
    BadFace,   // Crosses itself, or its border doesn't fit to it
    LineTouch, // An edge where parts of a solid touch without a wall between them, which nobody can make
    EmptyWall  // A round face that just reaches another face, so that the wall between them has no thickness
};

struct Fault {
    FaultKind kind = FaultKind::OpenEdge;
    int body = 0;           // Its place in the list
    int face = -1;          // Of that body, or -1
    double size = 0.0;      // Length of the edge, or of the border of the face, in mm
    std::vector<Vec3> line; // Along the edge, or around the face
};

/// What stops surfaces, usually imported ones, from being one clean solid. `small` is in mm.
[[nodiscard]] Result<std::vector<Fault>> FindFaults(const std::vector<Shape>& bodies, double small);

struct HealSpec {
    double gap = 0.1;          // The widest gap to close, in mm
    double small = 0.01;       // Shorter edges and narrower faces go away. 0 keeps them
    double hole = 0.0;         // Holes up to this size across get a patch, in mm. 0 leaves them open
    bool mergeFaces = false;   // Faces that go on into each other without an edge become one
};

struct Healed {
    Shape shape;
    std::vector<Fault> before;
    std::vector<Fault> left;
    double closedGap = 0.0; // The widest gap that had to be allowed, in mm
    int patches = 0;
    bool isSolid = false;
};

/// Repairs the bodies and joins them. It gives solids where they close, and surfaces where not. It
/// moves faces no further than it has to: small gaps are closed before wider ones are tried.
[[nodiscard]] Result<Healed> HealSurfaces(const std::vector<Shape>& bodies, const HealSpec& spec);

} // namespace spark3d::kernel
