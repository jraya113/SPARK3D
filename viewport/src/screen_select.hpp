#pragma once

#include "spark3d/viewport/viewport_types.hpp"

#include <array>
#include <optional>
#include <vector>

namespace spark3d::viewport::select {

/// A point of the model on its way to the screen. Everything in it changes evenly along a straight
/// line in the model, so a point between two of them is a mix of the two.
struct Seen {
    double x = 0.0; // Across the view, before the division that perspective needs
    double y = 0.0;
    double w = 1.0;
    double front = 1.0; // Negative when it is too near to the eye to be drawn
    double side = 1.0;  // Negative when the section plane cuts it away
    double depth = 0.0; // From the eye, along the direction that the camera looks in
};

struct ScreenPoint {
    double x = 0.0;
    double y = 0.0;
};

/// A rectangle in framebuffer pixels from the bottom left.
struct Window {
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;

    [[nodiscard]] bool Holds(const ScreenPoint& p) const { return p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1; }
};

/// How the camera brings the model to the screen.
struct View {
    std::array<double, 16> toClip{}; // Row by row. From the model to the cube that is drawn
    double halfWidth = 1.0;          // Of the view, in framebuffer pixels
    double halfHeight = 1.0;
    double left = 0.0;
    double bottom = 0.0;
    bool perspective = false;
    std::array<double, 3> eye{};
    std::array<double, 3> forward{};
    bool cut = false; // By a section plane
    std::array<double, 3> cutOrigin{};
    std::array<double, 3> cutNormal{}; // Points to what stays

    [[nodiscard]] Seen See(const std::array<double, 3>& point) const;
    [[nodiscard]] ScreenPoint OnScreen(const Seen& seen) const;
};

/// Whether something is drawn, and where.
enum class Fit {
    Gone, // Nothing of it is drawn
    Out,
    In, // All of it is in the window, or some of it when touching is enough
};

/// A corner, a straight line or a triangle with one, two or three `corners`. With `touching`, it is
/// in when the window touches it or lies inside it. Without, when all that is drawn of it is in the window.
[[nodiscard]] Fit FitOf(const Seen* corners, int count, const View& view, const Window& window, bool touching);

/// True when a point, a line or a convex outline of `count` points and the window have a point in common.
[[nodiscard]] bool Touches(const ScreenPoint* points, int count, const Window& window);

/// How far beside a straight line a point of the screen is, in pixels, and how deep the line is there.
struct Beside {
    double distance = 0.0;
    double depth = 0.0;
};
/// Nothing when the line is not drawn.
[[nodiscard]] std::optional<Beside> BesideLine(const Seen& from, const Seen& to, const View& view, double x, double y);

/// Something that a line of sight meets.
struct Found {
    SelectionInfo item;
    double depth = 0.0;
    int size = 0; // Smaller targets have smaller numbers
};

/// Puts the nearest first, and at the same depth the smallest target.
void SortByDepth(std::vector<Found>& found);

} // namespace spark3d::viewport::select
