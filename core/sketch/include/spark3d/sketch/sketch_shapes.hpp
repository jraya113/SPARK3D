#pragma once

#include "spark3d/sketch/sketch_editor.hpp"

#include <optional>
#include <string>
#include <vector>

namespace spark3d::sketch {

/// A shape that a few clicks draw. The comments say what each click gives.
enum class Shape {
    Line,                 // Start, end
    CircleCenter,         // Center, a point on it
    CircleTwoPoint,       // Both ends of a diameter
    CircleThreePoint,     // Three points on it
    CircleTangent,        // Three lines that it touches
    Ellipse,              // Center, end of one axis, a point at the other width
    ArcThreePoint,        // Start, end, a point between them
    ArcTangent,           // The end of a line or arc that it continues, end
    ArcCenter,            // Center, start, end
    RectTwoPoint,         // Two opposite corners
    RectThreePoint,       // Two corners along one side, a point on the opposite side
    RectCenter,           // Center, corner
    RectThreePointCenter, // Center, middle of one side, a point on a side next to it
    SlotCenters,          // Centers of both ends, a point on the side
    SlotOverall,          // Both ends, a point on the side
    SlotCenterPoint,      // Middle, center of one end, a point on the side
    SlotThreePointArc,    // Centers of both ends, a point on the center arc, a point on the side
    SlotCenterArc,        // Center of the arc, centers of both ends, a point on the side
    Polygon,              // Center, a corner, or the middle of a side when it is circumscribed
};

/// Which way a line or an arc goes on beyond its end at this point, as a vector of length one.
[[nodiscard]] std::optional<kernel::Vec2> DirectionBeyond(const document::SketchData& sketch, int point);

/// How many clicks draw it.
[[nodiscard]] std::size_t ClicksOf(Shape shape);

struct ShapeOptions {
    int sides = 6;
    bool circumscribed = false; // The circle touches the sides of the polygon, not its corners.
    bool construction = false;
    bool square = false;     // For ArcTangent: the arc leaves at a right angle instead of going straight on.
    bool centerline = false; // For lines. The other shapes become construction lines.
};

/// A size that the next click sets, and that can be typed instead.
struct ShapeSize {
    std::string label;
    bool isAngle = false; // In degrees, otherwise in mm
    double value = 0.0;   // Where the pointer is
};

/// A size that was typed, for one click of a shape.
struct TypedSize {
    std::size_t click = 0;
    std::size_t index = 0; // In what SizesOf returns for this click
    double value = 0.0;
    std::string formula; // Empty for a plain number
};

/// The sizes that the click after `clicks` sets when it lands on `at`.
[[nodiscard]] std::vector<ShapeSize> SizesOf(Shape shape, const std::vector<kernel::Vec2>& clicks, const kernel::Vec2& at);

/// The place nearest to `at` where the next click has the typed sizes. An empty entry leaves that
/// size free. Nothing when no such place exists.
[[nodiscard]] std::optional<kernel::Vec2> PlaceOf(Shape shape, const std::vector<kernel::Vec2>& clicks, const kernel::Vec2& at,
                                                  const std::vector<std::optional<double>>& typed);

/// Draws the shape as one edit, with the constraints that keep its form, and with dimensions for the
/// sizes that were typed. It shares the points that were clicked. `last` gets the point of the last
/// click, or 0 when the shape has none there.
EditError DrawShape(SketchEditor& editor, Shape shape, const std::vector<SketchClick>& clicks, const ShapeOptions& options = {},
                    const std::vector<TypedSize>& typed = {}, int* last = nullptr);

} // namespace spark3d::sketch
