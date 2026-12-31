#pragma once

#include "spark3d/document/sketch_data.hpp"

#include <vector>

namespace spark3d::trade {

/// Draws the outlines of a sketch. An outline inside another one is a hole.
class Outline {
public:
    /// With round corners when `radius` is not 0
    Outline& Rectangle(kernel::Vec2 middle, double width, double height, double radius = 0.0);
    Outline& Circle(kernel::Vec2 middle, double diameter);
    Outline& Polygon(const std::vector<kernel::Vec2>& corners);
    /// A piece of a ring, from one angle to another, in degrees
    Outline& RingPiece(double inner, double outer, double fromDeg, double toDeg);
    /// What rounds off an inner corner whose sides go right and up from it
    Outline& HollowCorner(kernel::Vec2 corner, double radius);
    /// A point on its own, for a bolt
    Outline& Dot(kernel::Vec2 at);
    /// Curves that begin and end on each other
    Outline& Closed(const std::vector<kernel::ProfileCurve>& curves);

    [[nodiscard]] const document::SketchData& Sketch() const { return sketch_; }

private:
    int Point(kernel::Vec2 at);
    void Line(int from, int to);
    void Arc(int middle, int from, int to);

    document::SketchData sketch_;
};

} // namespace spark3d::trade
