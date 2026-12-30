#pragma once

// Plain solids for the features of printed parts. Private to core/kernel.

#include "solid_helpers.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gp_Ax2.hxx>

#include <vector>

namespace spark3d::kernel::print {

using Out = Result<Shape>;

/// A place with its own directions. Points are (x, y, z) from it.
struct Place {
    gp_Pnt at;
    gp_Dir x;
    gp_Dir z;

    [[nodiscard]] gp_Dir Y() const { return z.Crossed(x); }
    [[nodiscard]] gp_Pnt Point(double u, double v, double w = 0.0) const {
        return at.Translated(gp_Vec(x) * u + gp_Vec(Y()) * v + gp_Vec(z) * w);
    }
    [[nodiscard]] gp_Vec Vector(double u, double v, double w) const { return {at, Point(u, v, w)}; }
};
/// `side` does not have to be at a right angle to `along`.
[[nodiscard]] Place PlaceOf(const Axis3& along, const Vec3& side);

/// A solid with a flat outline that is moved along `path`.
[[nodiscard]] TopoDS_Shape Prism(const std::vector<gp_Pnt>& corners, const gp_Vec& path);
struct Span {
    double from;
    double to;
};
[[nodiscard]] TopoDS_Shape Block(const Place& place, Span x, Span y, Span z);
[[nodiscard]] TopoDS_Shape Rod(const Place& place, double radius, Span z);

/// Unites the solids. Fails without any.
[[nodiscard]] Out United(const std::vector<TopoDS_Shape>& solids);
/// Solids that do not touch each other, as one tool.
[[nodiscard]] Out Together(const std::vector<TopoDS_Shape>& solids);

[[nodiscard]] double VolumeOf(const Shape& shape);

/// The border of a flat face as short lines in the coordinates of `place`, for quick tests of points.
class FlatBorder {
public:
    FlatBorder(const TopoDS_Shape& face, const Place& place);

    [[nodiscard]] bool Contains(const Vec2& p) const;
    [[nodiscard]] double DistanceTo(const Vec2& p) const;
    [[nodiscard]] Vec2 Min() const { return min_; }
    [[nodiscard]] Vec2 Max() const { return max_; }

private:
    std::vector<std::vector<Vec2>> lines_;
    Vec2 min_{1.0e100, 1.0e100};
    Vec2 max_{-1.0e100, -1.0e100};
};

} // namespace spark3d::kernel::print
