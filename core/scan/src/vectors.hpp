#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cmath>

namespace spark3d::scan {

using kernel::Vec3;

inline Vec3 Add(const Vec3& a, const Vec3& b, double s = 1.0) {
    return {a.x + s * b.x, a.y + s * b.y, a.z + s * b.z};
}
inline Vec3 Minus(const Vec3& a, const Vec3& b) { return Add(a, b, -1.0); }
inline Vec3 Times(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double Norm(const Vec3& v) { return std::sqrt(Dot(v, v)); }
inline Vec3 Unit(const Vec3& v) {
    const double length = Norm(v);
    return length > 0.0 ? Times(v, 1.0 / length) : Vec3{0.0, 0.0, 1.0};
}
/// Any direction square to `v`.
inline Vec3 SquareTo(const Vec3& v) {
    return Unit(Cross(v, std::abs(v.x) < 0.7 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
}

} // namespace spark3d::scan
