#pragma once

#include "spark3d/drawing/drawing.hpp"

#include <cmath>
#include <numbers>

namespace spark3d::drawing::detail {

inline constexpr double kPi = std::numbers::pi;

inline Vec2 Add(const Vec2& a, const Vec2& b) { return {a.u + b.u, a.v + b.v}; }
inline Vec2 Sub(const Vec2& a, const Vec2& b) { return {a.u - b.u, a.v - b.v}; }
inline Vec2 Mul(const Vec2& a, double s) { return {a.u * s, a.v * s}; }
inline double Dot(const Vec2& a, const Vec2& b) { return a.u * b.u + a.v * b.v; }
inline double Cross(const Vec2& a, const Vec2& b) { return a.u * b.v - a.v * b.u; }
inline double Length(const Vec2& a) { return std::hypot(a.u, a.v); }
inline double Distance(const Vec2& a, const Vec2& b) { return Length(Sub(a, b)); }
/// A quarter turn to the left.
inline Vec2 Left(const Vec2& a) { return {-a.v, a.u}; }
inline Vec2 Middle(const Vec2& a, const Vec2& b) { return Mul(Add(a, b), 0.5); }
inline Vec2 Unit(const Vec2& a) {
    const double length = Length(a);
    return length > 0.0 ? Mul(a, 1.0 / length) : Vec2{1.0, 0.0};
}
inline Vec2 Polar(const Vec2& center, double radius, double angle) {
    return {center.u + radius * std::cos(angle), center.v + radius * std::sin(angle)};
}

inline Vec3 Add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 Mul(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Vec3 Unit(const Vec3& a) {
    const double length = std::sqrt(Dot(a, a));
    return length > 0.0 ? Mul(a, 1.0 / length) : Vec3{0.0, 0.0, 1.0};
}

/// The point of the segment that is closest to `at`.
inline Vec2 Closest(const Vec2& at, const Vec2& from, const Vec2& to) {
    const Vec2 along = Sub(to, from);
    const double square = Dot(along, along);
    const double t = square > 0.0 ? std::fmin(1.0, std::fmax(0.0, Dot(Sub(at, from), along) / square)) : 0.0;
    return Add(from, Mul(along, t));
}

} // namespace spark3d::drawing::detail
