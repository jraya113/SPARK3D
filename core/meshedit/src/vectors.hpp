#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cmath>
#include <cstdint>

namespace spark3d::meshedit {

using kernel::Vec3;

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
inline double Distance(const Vec3& a, const Vec3& b) { return Length(a - b); }
/// The vector itself when it has no length.
inline Vec3 Unit(const Vec3& a) {
    const double length = Length(a);
    return length > 0.0 ? a * (1.0 / length) : a;
}
inline Vec3 AreaVector(const Vec3& a, const Vec3& b, const Vec3& c) { return Cross(b - a, c - a) * 0.5; }

/// A key for the edge between two corners, whichever comes first.
inline std::uint64_t EdgeKey(std::uint32_t a, std::uint32_t b) {
    return a < b ? (static_cast<std::uint64_t>(a) << 32) | b : (static_cast<std::uint64_t>(b) << 32) | a;
}

} // namespace spark3d::meshedit
