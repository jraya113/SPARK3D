#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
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

/// Where the surface of a weld ends on a part.
struct WeldToe {
    Vec3 at;
    Vec3 away;              // On the part, away from the weld
    Vec3 normal;            // Of the face of the part, outward
    double thickness = 0.0; // Of the part there. 0 when it has no face at the back

    friend bool operator==(const WeldToe&, const WeldToe&) = default;
};

/// A cut across a weld, for its strength.
struct WeldSection {
    Vec3 root;
    Vec3 along;            // The way that the weld runs
    Vec3 throat;           // From the root to the face
    double size = 0.0;     // Of the throat that counts, without what stands out
    double length = 0.0;   // Of the piece of the weld that it stands for
    int run = 0;           // Sections of a run follow each other without a sharp corner
    bool isRing = false;   // The run ends where it starts
    bool isWhole = false;  // The weld goes through the whole thickness
    std::array<WeldToe, 2> toes{}; // On the first and the second face

    friend bool operator==(const WeldSection&, const WeldSection&) = default;
};

struct WeldBead {
    Shape shape;         // One solid for each piece
    double length = 0.0; // Of the root, all pieces on both sides together
    double gap = 0.0;    // The largest one between the parts
    bool isClosed = false;
    bool standsOver = false; // A leg was longer than the face under it, so the weld is smaller
    Vec3 middle{};           // Of the first piece, at the root
    std::vector<WeldSection> sections{}; // Of fillets and grooves, in the order of the weld
};

enum class GrooveShape { Square,
                         V,
                         Bevel, // Only the first part slopes
                         U,
                         J }; // Half a U, in the first part

/// A weld in a groove between the edges of two plates or pipes, or where a plate stands on another part.
struct GrooveBead {
    GrooveShape shape = GrooveShape::V;
    double depth = 0.0;       // Of the weld, on each side. 0 goes through, or to the middle with `bothSides`
    double angleDegrees = 60.0; // Of a V or a U from side to side, or of the slope of a bevel or a J
    double rootGap = 0.0;     // Between the parts at the root. Parts that are closer than that get shorter
    double rootFace = 0.0;    // How much of `depth` stays without a slope at the root
    double rootRadius = 6.0;  // Of a U or a J
    double bulge = 0.0;       // How far the middle of the face stands out
    bool cutsParts = true;    // False when the parts are to stay as they are
    bool bothSides = false;
    bool allAround = false;
    double mostGap = 5.0; // Parts that are further apart than this do not meet
    WeldSpans spans{};
};

struct GrooveWeld {
    WeldBead bead;
    /// The parts with the groove. Null for one that stays as it is.
    Shape first;
    Shape second;
    TopologyHistory firstHistory;
    TopologyHistory secondHistory;
    bool wasPrepared = false; // The parts had a groove already, which the weld fills
    double thickness = 0.0;   // Of the thinner part
};

/// A solid weld in a groove. The faces are those beside the groove, on the side where the weld is seen: the
/// tops of two plates, or the side of a wall and the plate under it.
[[nodiscard]] Result<GrooveWeld> MakeGrooveBead(const WeldFaces& first, const WeldFaces& second, const GrooveBead& bead);

/// A solid fillet weld in the inside corner between two parts, or between two faces of one part.
[[nodiscard]] Result<WeldBead> MakeFilletBead(const WeldFaces& first, const WeldFaces& second, const FilletBead& bead);

} // namespace spark3d::kernel
