#include "height_spline.hpp"
#include "round_region_parts.hpp"

#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <gp_Dir.hxx>

#include <algorithm>
#include <cmath>
#include <utility>

// Distances and places on a round surface.
namespace spark3d::kernel::round_regions {

std::pair<double, double> AlongAndAway(const gp_Ax3& place, const gp_Pnt& p) {
    const gp_Vec from(place.Location(), p);
    const double z = from.Dot(gp_Vec(place.Direction()));
    return {z, (from - gp_Vec(place.Direction()) * z).Magnitude()};
}

gp_Ax3 PlaceAround(const gp_Pnt& origin, const gp_Vec& axis) {
    const gp_Dir z(axis);
    const gp_Dir x = std::abs(z.X()) < 0.9 ? gp_Dir(1, 0, 0) : gp_Dir(0, 1, 0);
    return {origin, z, gp_Dir(gp_Vec(x) - gp_Vec(z) * z.Dot(x))};
}

} // namespace spark3d::kernel::round_regions

namespace spark3d::kernel {

using namespace round_regions;

std::pair<gp_Pnt, gp_Vec> RoundSurface::Nearest(const gp_Pnt& p) const {
    if (kind == Kind::Plane) {
        const gp_Vec up(place.Direction());
        return {p.Translated(up * -gp_Vec(place.Location(), p).Dot(up)), up};
    }
    if (kind == Kind::Heights) {
        const auto [x, y] = Coordinates(p);
        const auto at = heights->At(x, y);
        const Vec3 foot = heights->PointAt(x, y);
        const gp_Vec normal = gp_Vec(place.Direction()) - gp_Vec(place.XDirection()) * at.slopeX - gp_Vec(place.YDirection()) * at.slopeY;
        return {gp_Pnt(foot.x, foot.y, foot.z), normal.Normalized()};
    }
    const gp_Vec z(place.Direction());
    const gp_Vec from(place.Location(), p);
    if (kind == Kind::Sphere) {
        const double length = from.Magnitude();
        const gp_Vec out = length > 1.0e-12 ? from / length : gp_Vec(place.XDirection());
        return {place.Location().Translated(out * radius), out};
    }
    const double height = from.Dot(z);
    gp_Vec out = from - z * height;
    const double away = out.Magnitude();
    const bool onAxis = away < 1.0e-9 * (1.0 + radius);
    out = onAxis ? gp_Vec(place.XDirection()) : out / away;
    switch (kind) {
    case Kind::Cone: {
        // Along the line of the cone in the half plane of the point, but not past the tip
        const double c = std::cos(second);
        const double s = std::sin(second);
        double t = height * c + (away - radius) * s;
        t = std::max(t, -radius / s);
        const gp_Pnt near = place.Location().Translated(z * (t * c) + out * (radius + t * s));
        const bool tip = radius + t * s < 1.0e-6 * (1.0 + radius);
        return {near, tip ? gp_Vec() : out * c - z * s};
    }
    case Kind::Torus: {
        const gp_Pnt middle = place.Location().Translated(out * radius);
        const gp_Vec tube(middle, p);
        const double length = tube.Magnitude();
        const gp_Vec normal = length > 1.0e-12 ? tube / length : out;
        return {middle.Translated(normal * second), normal};
    }
    default: return {place.Location().Translated(z * height + out * radius), out};
    }
}

double RoundSurface::Distance(const gp_Pnt& p) const {
    if (kind == Kind::Plane) {
        return gp_Vec(place.Location(), p).Dot(gp_Vec(place.Direction()));
    }
    if (kind == Kind::Heights) {
        const auto [foot, normal] = Nearest(p);
        return gp_Vec(foot, p).Dot(normal);
    }
    if (kind == Kind::Sphere) {
        return place.Location().Distance(p) - radius;
    }
    const auto [height, away] = AlongAndAway(place, p);
    switch (kind) {
    case Kind::Cone: return (away - radius) * std::cos(second) - height * std::sin(second);
    case Kind::Torus: return std::hypot(away - radius, height) - second;
    default: return away - radius;
    }
}

std::pair<double, double> RoundSurface::Coordinates(const gp_Pnt& p) const {
    const gp_Vec from(place.Location(), p);
    const double height = from.Dot(gp_Vec(place.Direction()));
    const double x = from.Dot(gp_Vec(place.XDirection()));
    const double y = from.Dot(gp_Vec(place.YDirection()));
    if (kind == Kind::Plane) {
        return {x, y};
    }
    if (kind == Kind::Heights) {
        // From the place below the point, along the slope there, until the surface looks at the point.
        double atX = x, atY = y;
        for (int pass = 0; pass < 60; ++pass) {
            const auto at = heights->At(atX, atY);
            const double share = 1.0 / (1.0 + at.slopeX * at.slopeX + at.slopeY * at.slopeY);
            const double off = ((x - atX) * -at.slopeX + (y - atY) * -at.slopeY + height - at.height) * share;
            const double nextX = x + at.slopeX * off, nextY = y + at.slopeY * off;
            const double moved = std::abs(nextX - atX) + std::abs(nextY - atY);
            atX = nextX;
            atY = nextY;
            if (moved < 1.0e-11) {
                break;
            }
        }
        return {atX, atY};
    }
    const double u = std::atan2(y, x);
    const double away = std::hypot(x, y);
    switch (kind) {
    case Kind::Cone: return {u, height * std::cos(second) + (away - radius) * std::sin(second)};
    case Kind::Sphere: return {u, std::atan2(height, away)};
    case Kind::Torus: return {u, std::atan2(height, away - radius)};
    default: return {u, height};
    }
}

Handle(Geom_Surface) RoundSurface::Make() const {
    switch (kind) {
    case Kind::Cone: return new Geom_ConicalSurface(place, second, radius);
    case Kind::Sphere: return new Geom_SphericalSurface(place, radius);
    case Kind::Torus: return new Geom_ToroidalSurface(place, radius, second);
    case Kind::Plane: return new Geom_Plane(place);
    case Kind::Heights: return SplineOf(*heights);
    default: return new Geom_CylindricalSurface(place, radius);
    }
}

double RoundTolerance(const ClosedMesh& mesh) {
    gp_Pnt low = mesh.points.front();
    gp_Pnt high = low;
    for (const auto& p : mesh.points) {
        low.SetCoord(std::min(low.X(), p.X()), std::min(low.Y(), p.Y()), std::min(low.Z(), p.Z()));
        high.SetCoord(std::max(high.X(), p.X()), std::max(high.Y(), p.Y()), std::max(high.Z(), p.Z()));
    }
    return 2.0 * mesh.tolerance + 2.0e-5 * low.Distance(high);
}

} // namespace spark3d::kernel
