#pragma once

#include "spark3d/assembly/constraint_types.hpp"

#include <cmath>
#include <numbers>

// Points, directions, and places for the solver of constraints.
namespace spark3d::assembly::solving {

using kernel::Plane3;
using kernel::Vec3;
using Form = Datum::Form;

constexpr double kPi = std::numbers::pi;
constexpr double kRadians = kPi / 180.0;
// Residuals have no unit: lengths are divided by the size of the parts, angles are in radians.
constexpr double kTolerance = 1.0e-9; // Good enough to stop
constexpr double kHolds = 1.0e-7;     // Good enough to call the constraint met

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& v, double s) { return {v.x * s, v.y * s, v.z * s}; }
inline double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }
inline Vec3 Unit(const Vec3& v) {
    const double length = Length(v);
    return length > 1.0e-12 ? v * (1.0 / length) : Vec3{1.0, 0.0, 0.0};
}
inline Vec3 Square(const Vec3& v) { // Any direction square to v
    return Unit(Cross(v, std::abs(v.x) < 0.6 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
}

inline Vec3 TurnBy(const Plane3& place, const Vec3& v) {
    return place.xDir * v.x + Cross(place.normal, place.xDir) * v.y + place.normal * v.z;
}
inline Vec3 ToModel(const Plane3& place, const Vec3& point) { return place.origin + TurnBy(place, point); }
inline Datum ToModel(const Plane3& place, Datum datum) {
    datum.point = ToModel(place, datum.point);
    datum.direction = TurnBy(place, datum.direction);
    datum.xDir = TurnBy(place, datum.xDir);
    return datum;
}

/// `v` turned around the direction of `turn` by its length, in radians.
inline Vec3 Turned(const Vec3& v, const Vec3& turn) {
    const double angle = Length(turn);
    if (angle < 1.0e-300) {
        return v;
    }
    const Vec3 axis = turn * (1.0 / angle);
    return v * std::cos(angle) + Cross(axis, v) * std::sin(angle) + axis * (Dot(axis, v) * (1.0 - std::cos(angle)));
}

/// The mirror image in a plane. A direction that points out of the material still does.
inline Datum Mirrored(Datum datum, const Datum& plane) {
    const Vec3& n = plane.direction;
    const auto across = [&](const Vec3& v) { return v - n * (2.0 * Dot(v, n)); };
    datum.point = plane.point + across(datum.point - plane.point);
    datum.direction = across(datum.direction);
    datum.xDir = across(datum.xDir);
    return datum;
}

/// Turns a part around a point of the model and then moves it.
inline Plane3 Moved(const Plane3& place, const Vec3& pivot, const Vec3& turn, const Vec3& move) {
    Plane3 out;
    out.normal = Unit(Turned(place.normal, turn));
    const Vec3 x = Turned(place.xDir, turn);
    out.xDir = Unit(x - out.normal * Dot(x, out.normal));
    out.origin = pivot + Turned(place.origin - pivot, turn) + move;
    return out;
}

inline Vec3 CenterOf(const RigidPart& part) {
    return ToModel(part.place, (part.bounds.min + part.bounds.max) * 0.5);
}

inline double Wrapped(double angle) { return std::remainder(angle, 2.0 * kPi); }

} // namespace spark3d::assembly::solving
