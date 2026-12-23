#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::connect {

/// Ways to join faces with material. None of them looks at loads. Saved documents store the number, so
/// append new ones.
enum class ConnectStyle {
    SmoothArms, // Round arms that meet in a ball in the middle and widen towards the faces
    FlatArms,   // The same with flat sides, for milling
    Chain,      // Round arms from face to face, over the shortest way that reaches all
    Web,        // Thinner arms with a plate between them. For faces whose arms lie about in one plane
    Block,      // Everything between the faces
    Frame,      // Lattice girders as if cut from plate, on a plate on each face. They meet as the arms do
};
inline constexpr int kConnectStyles = 6;

struct FaceToConnect {
    kernel::Shape body;
    int face = 0; // Flat, or the outside of a round part
};

struct ConnectSpec {
    ConnectStyle style = ConnectStyle::SmoothArms;
    double amount = 0.5;    // Of material, from 0 to 1
    double clearance = 2.0; // Least distance to the bodies to avoid
};

/// A solid between two or more faces that goes around the bodies in `avoid`. It touches the faces, covers
/// them without reaching over their edges, and takes no space from the bodies that these belong to. The result
/// is always a sound solid. Where none can be made, the error says what to change.
[[nodiscard]] kernel::Result<kernel::Shape> ConnectFaces(const std::vector<FaceToConnect>& faces, const std::vector<kernel::Shape>& avoid,
                                                         const ConnectSpec& spec);

} // namespace spark3d::connect
