#pragma once

#include "spark3d/motion/motion_scene.hpp"

#include <cmath>
#include <numbers>

namespace spark3d::motion {

inline constexpr double kDegrees = 180.0 / std::numbers::pi;

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& v, double s) { return {v.x * s, v.y * s, v.z * s}; }
inline double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }
inline Vec3 Unit(const Vec3& v) {
    const double length = Length(v);
    return length > 1.0e-12 ? v * (1.0 / length) : Vec3{0.0, 0.0, 1.0};
}
/// Any direction square to v
inline Vec3 Square(const Vec3& v) { return Unit(Cross(v, std::abs(v.x) < 0.6 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0})); }

inline Vec3 TurnedBy(const Plane3& place, const Vec3& v) {
    return place.xDir * v.x + Cross(place.normal, place.xDir) * v.y + place.normal * v.z;
}
inline Vec3 ToModel(const Plane3& place, const Vec3& point) { return place.origin + TurnedBy(place, point); }
inline Vec3 ToPart(const Plane3& place, const Vec3& point) {
    const Vec3 way = point - place.origin;
    return {Dot(way, place.xDir), Dot(way, Cross(place.normal, place.xDir)), Dot(way, place.normal)};
}

} // namespace spark3d::motion
