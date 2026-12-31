#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// The faces of one part at a weld.
struct WeldFaces {
    Shape body;
    std::vector<int> faces;
};

/// Pieces of a weld along a seam. Without a length, the weld goes all along.
struct WeldSpans {
    double each = 0.0;
    double pitch = 0.0;   // From the start of one to the start of the next. 0 makes one piece in the middle
    int count = 0;        // 0 makes as many as fit
    bool staggered = false; // The pieces on the second side are shifted by half a pitch
};

enum class WeldCorner { Miter, // The faces of two beads go on until they meet
                        Round };

/// The size of a fillet weld.
struct FilletBead {
    double firstLeg = 6.0;  // Along the faces of the first part
    double secondLeg = 0.0; // Along those of the second one. 0 takes the same
    bool isThroat = false;  // `firstLeg` is the throat of a weld with equal legs instead
    double bulge = 0.0;     // How far the middle of the face stands out. Below 0, it is hollow
    WeldCorner corner = WeldCorner::Miter;
    double mostGap = 0.0; // Parts that are further apart than this do not meet
    bool allAround = false; // Follows one of the parts all the way around
    bool bothSides = false; // Also at the back of the wall, or inside a tube
    WeldSpans spans{};
};

struct WeldBead {
    Shape shape;         // One solid for each piece
    double length = 0.0; // Of the root, all pieces on both sides together
    double gap = 0.0;    // The largest one between the parts
    bool isClosed = false;
    bool standsOver = false; // A leg is longer than the face under it
    Vec3 middle{};           // Of the first piece, at the root
};

/// A solid fillet weld in the inside corner between two parts, or between two faces of one part.
[[nodiscard]] Result<WeldBead> MakeFilletBead(const WeldFaces& first, const WeldFaces& second, const FilletBead& bead);

} // namespace spark3d::kernel
