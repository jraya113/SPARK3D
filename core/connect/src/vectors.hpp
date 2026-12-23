#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cmath>

namespace spark3d::connect {

using kernel::Vec2;
using kernel::Vec3;

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
/// The vector itself when it has no length.
inline Vec3 Unit(const Vec3& a) {
    const double length = Length(a);
    return length > 0.0 ? a * (1.0 / length) : a;
}
/// The part of `a` at a right angle to the unit vector `n`.
inline Vec3 Across(const Vec3& a, const Vec3& n) { return a - n * Dot(a, n); }
inline Vec3 AnyAcross(const Vec3& n) {
    return Unit(Cross(n, std::abs(n.x) < 0.8 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
}

} // namespace spark3d::connect
