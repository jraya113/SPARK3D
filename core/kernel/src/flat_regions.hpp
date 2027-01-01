#pragma once

#include <TopoDS_Face.hxx>
#include <gp_XY.hxx>

#include <optional>
#include <vector>

// Private to core/kernel: outlines of lines and circle arcs in the plane z = 0, and what lies deep inside them.
namespace spark3d::kernel::detail {

/// A line or an arc from `start` to `end`. An arc has a radius above zero, and a turn that is positive against the clock.
struct FlatCurve {
    gp_XY start;
    gp_XY end;
    gp_XY centre;
    double radius = 0.0;
    double turn = 0.0;
    bool isOpen = false; // Gets no wall

    [[nodiscard]] gp_XY At(double where) const; // From 0 at the start to 1 at the end
    [[nodiscard]] gp_XY Along(double where) const;
    [[nodiscard]] double DistanceTo(const gp_XY& point) const;
    /// Where the point is along the curve. Nothing when it is not on it.
    [[nodiscard]] std::optional<double> Find(const gp_XY& point) const;
    [[nodiscard]] FlatCurve Part(double from, double to) const;
};

/// The closed outlines of an area, which lies on their left.
using Outlines = std::vector<FlatCurve>;

/// The outlines of a face in a plane z = constant. Nothing when it has other curves than lines and circles.
[[nodiscard]] std::optional<Outlines> OutlinesOf(const TopoDS_Face& face);

/// What is inside all `areas` and at least `distance` away from their outlines, apart from the open ones. Empty when nothing is.
[[nodiscard]] std::vector<TopoDS_Face> DeepInside(const std::vector<const Outlines*>& areas, double distance);

} // namespace spark3d::kernel::detail
