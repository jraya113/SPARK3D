#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/steel_sections.hpp"

#include <array>
#include <vector>

/// Forces in frames of straight bars, with rigid or hinged ends (linear, without the shear flexibility of the bars).
/// All values are in N, m and Pa.
namespace spark3d::bim {

/// Three movements or forces, and three turns or moments
using Six = std::array<double, 6>;

struct FrameNode {
    Vec3 at{};
    std::array<bool, 6> isHeld{}; // By a support
};

struct FrameBar {
    std::size_t from = 0;
    std::size_t to = 0;
    double e = 210.0e9;
    double g = 80.77e9;
    SectionValues section{};
    Vec3 side{0.0, 1.0, 0.0}; // Square to the bar. The upright direction of the section follows from it.
    bool isHingedFrom = false; // Free to bend there, but not to twist
    bool isHingedTo = false;
};

struct FrameLoad {
    std::vector<Six> nodes;   // One for each node, or empty
    std::vector<Vec3> bars{}; // N for each meter of the bar, in the directions of space. One for each bar, or empty
};

/// What one end of a bar gets from the node, in the directions of the bar: along it, to the side and up
struct BarEnds {
    Six from{};
    Six to{};
};

struct FrameAnswer {
    std::vector<Six> moves;     // Of each node
    std::vector<Six> reactions; // Of each node, 0 where nothing holds it
    std::vector<BarEnds> bars;
};

/// One answer for each load. Fails when the frame or a part of it can move freely, and names a node.
[[nodiscard]] Result<std::vector<FrameAnswer>> SolveFrame(const std::vector<FrameNode>& nodes, const std::vector<FrameBar>& bars, const std::vector<FrameLoad>& loads);

} // namespace spark3d::bim
