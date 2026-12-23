#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/kernel/ply.hpp"

#include <functional>
#include <string>
#include <vector>

namespace spark3d::document {

/// One layer of a composite part.
struct LayupPly {
    std::string material;
    double thickness = 0.25; // mm, when it has set
    double angle = 0.0;      // Of the fibers in degrees, counterclockwise from the direction of 0 degrees
    int boundary = -1;       // Which of FeatureNode::referenceFeatureIds is its outline. -1 covers all faces

    bool operator==(const LayupPly&) const = default;
};

/// The layers from the mold outwards.
struct Layup {
    std::vector<LayupPly> plies;

    bool operator==(const Layup&) const = default;
};

inline constexpr std::size_t kMostPlies = 200;

/// What a designer looks at first. A layup that is not symmetric warps when it cools down, and one that
/// is not balanced twists when it is pulled.
struct LayupBalance {
    double thickness = 0.0; // Where every layer lies
    bool isSymmetric = false;
    bool isBalanced = false;
};
[[nodiscard]] LayupBalance BalanceOf(const Layup& layup);

/// Adds the same layers in the opposite order. With `shareLast`, the last one stays single in the middle.
void MirrorLayup(Layup& layup, bool shareLast);

/// The angle of the fibers between -90 (not included) and 90.
[[nodiscard]] double FiberAngle(double degrees);

/// A layer as it is cut from the roll. One whose outline has several parts has a pattern for each.
struct PlyPiece {
    int number = 0; // From 1, in the order in which the layers are put down
    LayupPly ply;
    double area = 0.0; // mm2 on the surface
    std::vector<kernel::PlyPattern> patterns;
    std::string problem{}; // Why there are no patterns, such as a surface that closes around itself
};
/// The layers of a CompositeLayup as it is now. Fails when a face or a sketch is gone.
[[nodiscard]] kernel::Result<std::vector<PlyPiece>> PlyPiecesOf(const ICommandSession& session, const FeatureNode& layup);

/// The list of the layers for a spreadsheet, with masses. `densityOf` gives kg/m3 for the name of a material.
[[nodiscard]] std::string PlyListCsv(const std::vector<PlyPiece>& pieces, const std::function<double(const std::string&)>& densityOf);

} // namespace spark3d::document
