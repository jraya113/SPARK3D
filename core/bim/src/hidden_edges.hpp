#pragma once

#include "outline.hpp"

#include <optional>
#include <string>
#include <vector>

/// The edges of many shapes that someone sees who looks along z from above
namespace spark3d::bim {

/// A shape turned so that z points to the viewer
struct TurnedShape {
    ElementMesh mesh;
    std::vector<Loop> cut; // What the plane cuts of it, see SectionOf
};

struct SeenEdge {
    std::size_t shape = 0;
    Point2 from{};
    Point2 to{};
};

/// The visible pieces of the edges between faces. `plane`: what is above this height is cut away. Lines between faces that
/// meet almost flat are left out.
[[nodiscard]] std::vector<SeenEdge> SeenEdgesOf(const std::vector<TurnedShape>& shapes, std::optional<double> plane);

/// The stretches of a line inside the loops, each from 0 to 1
[[nodiscard]] std::vector<std::pair<double, double>> InsideOf(const std::vector<Loop>& loops, const Point2& from, const Point2& to);

/// The edges of the cut faces, without those between two shapes of one material that touch. `materials` has one for each shape.
[[nodiscard]] std::vector<SeenEdge> CutEdgesOf(const std::vector<TurnedShape>& shapes, const std::vector<std::string>& materials);

} // namespace spark3d::bim
