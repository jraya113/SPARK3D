#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cmath>
#include <numbers>

namespace spark3d::mbd::math {

using kernel::Vec3;

inline constexpr double kPi = std::numbers::pi;

inline Vec3 Add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 Sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 Mul(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
inline Vec3 Unit(const Vec3& a) {
    const double length = Length(a);
    return length > 1.0e-12 ? Mul(a, 1.0 / length) : Vec3{0.0, 0.0, 1.0};
}
inline constexpr double kSameWay = 1.0e-4; // Sine of an angle that counts as none
inline bool Parallel(const Vec3& a, const Vec3& b) { return Length(Cross(a, b)) < kSameWay; }
inline bool Square(const Vec3& a, const Vec3& b) { return std::abs(Dot(a, b)) < kSameWay; }
/// Of a point from a line.
inline double FromAxis(const Vec3& at, const Vec3& point, const Vec3& direction) { return Length(Cross(Sub(at, point), direction)); }

} // namespace spark3d::mbd::math
