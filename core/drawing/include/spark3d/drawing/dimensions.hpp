#pragma once

#include "spark3d/drawing/view_geometry.hpp"

#include <optional>
#include <string>
#include <vector>

namespace spark3d::drawing {

/// Where an anchor is in a view: a point, a straight line, or a circle around `from`.
struct AnchorPlace {
    enum class Kind { Point,
                      Line,
                      Circle };
    Kind kind = Kind::Point;
    Vec2 from{};
    Vec2 to{};
    double radius = 0.0;
    double start = 0.0; // Of an arc, in radians counter-clockwise from the right
    double sweep = 0.0; // Of a circle or arc
};

/// Nothing when the edge is gone or no longer has such a place.
[[nodiscard]] std::optional<AnchorPlace> Locate(const ViewGeometry& geometry, const Anchor& anchor);
/// Where all anchors of a dimension are. The nearest and farthest places of a circle depend on the other end.
/// Nothing when one of them is gone.
[[nodiscard]] std::optional<std::vector<AnchorPlace>> PlacesOf(const ViewGeometry& geometry, const Dimension& dimension);

/// Whether a click near the end of an edge means the end, or the edge when it
/// is nearer to the click.
enum class PickFirst { Nearest,
                       Points };

/// What a click at `at` holds on to, within `reach`. An end of an edge comes
/// before the edge only close to it, unless `first` is Points. Centers always
/// come before lines. All in the coordinates of the view. `hidden` also allows
/// edges that are only drawn as hidden lines. A visible edge beside one wins, unless
/// the click is much closer to the hidden one.
[[nodiscard]] std::optional<Anchor> PickAnchor(const ViewGeometry& geometry, const Vec2& at, double reach, bool hidden,
                                               PickFirst first = PickFirst::Nearest);
/// The circle on which holes lie, when it goes through this place. Only for a view that shows such circles.
[[nodiscard]] std::optional<Anchor> PickHoleCircle(const ViewGeometry& geometry, const Vec2& at, double reach);
/// The edge of any kind that is nearest to this place, for what only needs to know the part, such as a balloon.
/// Visible edges win over hidden ones as in PickAnchor.
[[nodiscard]] const SourceEdge* PickEdge(const ViewGeometry& geometry, const Vec2& at, double reach, bool hidden);

/// The place on an edge that is closest to `at`.
[[nodiscard]] Vec2 NearestOn(const SourceEdge& edge, const Vec2& at);

/// Decides which dimension fits what was picked and where its text is. With one anchor: the length
/// of a line, or the size of a circle. With two: the distance or the angle between them.
[[nodiscard]] kernel::Result<Dimension> MakeDimension(const View& view, const ViewGeometry& geometry,
                                                      const std::vector<Anchor>& picked, const Vec2& textAt);

/// Whether this end of a dimension is on a circle, so that it can hold on to its center or a side of it.
[[nodiscard]] bool IsOnCircle(const ViewGeometry& geometry, const Anchor& anchor);

/// The overall width below a view and the height at its left. Leaves out what no corner reaches,
/// such as the width of a ball.
[[nodiscard]] std::vector<Dimension> OverallDimensions(const View& view, const ViewGeometry& geometry);

/// The size in millimetres or degrees. Nothing when an edge is gone.
[[nodiscard]] std::optional<double> Measure(const ViewGeometry& geometry, const Dimension& dimension);

/// The angle in degrees between two lines, on the side where `at` is. Nothing for parallel lines.
[[nodiscard]] std::optional<double> AngleAt(const AnchorPlace& a, const AnchorPlace& b, const Vec2& at);

/// The number with its prefix, suffix and tolerance on one line, such as "Ø20 ±0.1". Lengths are given
/// in mm and written in the unit of the dimension.
[[nodiscard]] std::string DimensionText(const Dimension& dimension, double value);
/// The same in pieces: `upper` stands above `lower`, between the other two. Both are empty when all is on one line.
struct DimensionTexts {
    std::string before;
    std::string upper;
    std::string lower;
    std::string after;
};
[[nodiscard]] DimensionTexts TextsOf(const Dimension& dimension, double value);
/// Without needless zeros, and with a point.
[[nodiscard]] std::string NumberText(double value, int decimals);
/// A length in a unit of so many mm. An inch gets one more digit. In inches, ASME has no zero before
/// the point and keeps those at the end.
[[nodiscard]] std::string LengthNumber(double mm, double unit, int decimals, DimensionStandard standard = DimensionStandard::Iso);
/// What was typed as the value of a geometric tolerance, with the zeros that the standard wants.
[[nodiscard]] std::string ToleranceNumber(const std::string& typed, double unit, DimensionStandard standard);

/// A dimension for a size of the model that the view can show, tied to that size. Its text is beside the part at a
/// distance that suits the scale.
[[nodiscard]] Dimension DimensionFor(const View& view, const ViewSize& size);
/// The size of the model that a dimension shows, or an empty text for one that measures edges.
[[nodiscard]] std::string ModelSizeOf(const Dimension& dimension);

/// Stores where the anchors are now, for when their edges disappear.
void RememberPlaces(const ViewGeometry& geometry, std::vector<Anchor>& anchors);

} // namespace spark3d::drawing
