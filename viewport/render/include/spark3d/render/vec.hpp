#pragma once

#include <algorithm>
#include <cmath>

namespace spark3d::render {

/// A color, a point or a direction. Colors are linear RGB.
struct Vec3f {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;

    friend constexpr bool operator==(const Vec3f&, const Vec3f&) = default;
    constexpr Vec3f operator-() const { return {-x, -y, -z}; }
    constexpr Vec3f& operator+=(const Vec3f& b) {
        x += b.x;
        y += b.y;
        z += b.z;
        return *this;
    }
    constexpr Vec3f& operator*=(const Vec3f& b) {
        x *= b.x;
        y *= b.y;
        z *= b.z;
        return *this;
    }
};

constexpr Vec3f operator+(const Vec3f& a, const Vec3f& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
constexpr Vec3f operator-(const Vec3f& a, const Vec3f& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
constexpr Vec3f operator*(const Vec3f& a, const Vec3f& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
constexpr Vec3f operator*(const Vec3f& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
constexpr Vec3f operator*(float s, const Vec3f& a) { return a * s; }
constexpr Vec3f operator/(const Vec3f& a, float s) { return a * (1.0F / s); }

constexpr float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr Vec3f Cross(const Vec3f& a, const Vec3f& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float Length(const Vec3f& a) { return std::sqrt(Dot(a, a)); }
/// Zero stays zero.
inline Vec3f Normalized(const Vec3f& a) {
    const float length = Length(a);
    return length > 0.0F ? a / length : a;
}
constexpr Vec3f Mix(const Vec3f& a, const Vec3f& b, float t) { return a * (1.0F - t) + b * t; }
constexpr float Mix(float a, float b, float t) { return a * (1.0F - t) + b * t; }
constexpr float MaxOf(const Vec3f& a) { return std::max(a.x, std::max(a.y, a.z)); }
constexpr float Luminance(const Vec3f& c) { return 0.2126F * c.x + 0.7152F * c.y + 0.0722F * c.z; }

} // namespace spark3d::render
