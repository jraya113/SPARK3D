#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <memory>
#include <vector>

namespace spark3d::kernel {

/// A smooth surface over a plane: the height above it changes as a cubic spline with even steps in both directions.
struct HeightSurface {
    Plane3 place;                    // Its normal is the way up
    double fromX = 0.0, fromY = 0.0; // Where it starts, seen from the origin of `place`, in mm
    double stepX = 1.0, stepY = 1.0; // The width of one piece
    int piecesX = 0, piecesY = 0;
    std::vector<double> heights;     // (piecesX + 3) * (piecesY + 3) control values, all of the first X first

    struct Values {
        double height = 0.0, slopeX = 0.0, slopeY = 0.0;
    };
    /// Outside of its range, the surface goes on straight.
    [[nodiscard]] Values At(double x, double y) const;
    [[nodiscard]] Vec3 PointAt(double x, double y) const;
    /// The place on the plane and the height above it.
    [[nodiscard]] Vec3 InPlace(const Vec3& point) const;
};

/// A part of the outline of a free surface, from one place to the next, in mm along X and Y of its plane.
struct FreeBorder {
    std::vector<Vec2> points;
    int joins = -1; // The number of the surface that it runs into smoothly, or -1 where it ends freely
};

struct FreeSurface {
    HeightSurface surface;
    /// Closed outlines. The first is the outer one, and the others go around openings.
    std::vector<std::vector<FreeBorder>> outlines;
};

/// One face. Its borders are smooth lines through the points of each part.
[[nodiscard]] Result<Shape> MakeFreeSurface(const FreeSurface& surface);

/// Where a face, continued beyond its borders, is nearest to a place. Flat and round faces go on as far as needed,
/// and others end at their borders.
class NearestOnFace {
public:
    explicit NearestOnFace(const Shape& face);

    struct Foot {
        Vec3 point{}, normal{};
        double distance = 0.0;
        bool isInside = false; // Inside of the borders, or nearly
    };
    /// Not found when the face is not usable, or the place has no nearest one, such as the axis of a cylinder.
    [[nodiscard]] bool Find(const Vec3& place, Foot& foot) const;

private:
    struct Parts;
    std::shared_ptr<Parts> parts_;
};

} // namespace spark3d::kernel
