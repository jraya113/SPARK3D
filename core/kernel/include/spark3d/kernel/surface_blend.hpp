#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// How smoothly one surface goes over into another one. Each step includes the ones before it.
enum class Smoothness {
    Touching,  // G0: they meet
    Tangent,   // G1: without a sharp edge
    Curvature, // G2: also equally bent, so that reflections have no kink
    Flowing,   // G3: also the change of the bend is the same
};

/// One end of a blend: edges that follow on each other, and how the blend leaves the faces there.
struct BlendRim {
    Shape body;
    std::vector<int> edges;
    Smoothness smoothness = Smoothness::Curvature;
    double tension = 1.0;   // How far the blend keeps to the direction of the face, from 0.05 to 5
    bool otherFace = false; // Goes on from the second face beside the edges
};

/// A surface from some edges to others.
[[nodiscard]] Result<Shape> BlendEdges(const BlendRim& from, const BlendRim& to);

struct MatchSpec {
    Smoothness smoothness = Smoothness::Curvature;
    /// Which part of the surface may change, from the edge on: 1 is all of it.
    double reach = 1.0;
    /// Takes the nearest points of the other edge instead of all of it from end to end.
    bool nearest = false;
    bool otherFace = false; // Follows the second face beside the other edge
};

/// Bends the face beside an open edge of `surface` so that it meets an edge of another body smoothly.
/// The face must have four sides, or be a tube.
[[nodiscard]] Result<Shape> MatchEdge(const Shape& surface, int edge, const Shape& other, int otherEdge, const MatchSpec& spec);

} // namespace spark3d::kernel
