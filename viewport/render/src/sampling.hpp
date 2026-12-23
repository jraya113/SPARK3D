#pragma once

#include "spark3d/render/vec.hpp"

#include <array>
#include <cstdint>
#include <numbers>

namespace spark3d::render {

inline constexpr float kPi = std::numbers::pi_v<float>;

[[nodiscard]] constexpr std::uint32_t HashOf(std::uint32_t x) {
    x ^= x >> 16U;
    x *= 0x7feb352dU;
    x ^= x >> 15U;
    x *= 0x846ca68bU;
    x ^= x >> 16U;
    return x;
}
[[nodiscard]] constexpr std::uint32_t HashOf(std::uint32_t a, std::uint32_t b) { return HashOf(a ^ (HashOf(b) + 0x9e3779b9U + (a << 6U) + (a >> 2U))); }

/// Evenly spread random numbers for one pixel: Sobol points, shuffled and scrambled anew for each
/// pair of numbers (after Burley, "Practical Hash-based Owen Scrambling", 2020).
class Sampler {
public:
    Sampler(std::uint32_t pixel, std::uint32_t sample) : seed_(HashOf(pixel)), index_(sample) {}

    [[nodiscard]] std::array<float, 2> Next2() {
        const std::uint32_t seed = HashOf(seed_, ++pair_);
        if (pair_ > kSpreadPairs) {
            // Late choices gain nothing from an even spread, and plain random numbers are quicker.
            const std::uint32_t x = HashOf(seed ^ (index_ * 0x9e3779b9U));
            return {ToFloat(x), ToFloat(HashOf(x + 0x632be5abU))};
        }
        const std::uint32_t index = Scramble(Reverse(index_), seed);
        const std::uint32_t order = Reverse(index);
        const std::uint32_t x = Reverse(Scramble(order, HashOf(seed, 1)));
        const std::uint32_t y = Reverse(Scramble(Reverse(Second(order)), HashOf(seed, 2)));
        return {ToFloat(x), ToFloat(y)};
    }
    [[nodiscard]] float Next() { return Next2()[0]; }

private:
    static constexpr std::uint32_t kSpreadPairs = 14;

    [[nodiscard]] static constexpr std::uint32_t Reverse(std::uint32_t x) {
        x = (x << 16U) | (x >> 16U);
        x = ((x & 0x00ff00ffU) << 8U) | ((x & 0xff00ff00U) >> 8U);
        x = ((x & 0x0f0f0f0fU) << 4U) | ((x & 0xf0f0f0f0U) >> 4U);
        x = ((x & 0x33333333U) << 2U) | ((x & 0xccccccccU) >> 2U);
        x = ((x & 0x55555555U) << 1U) | ((x & 0xaaaaaaaaU) >> 1U);
        return x;
    }
    /// The second Sobol number. The first one is the index with its bits reversed.
    [[nodiscard]] static constexpr std::uint32_t Second(std::uint32_t index) {
        std::uint32_t result = 0;
        for (std::uint32_t v = 1U << 31U; index != 0; index >>= 1U, v ^= v >> 1U) {
            if ((index & 1U) != 0) {
                result ^= v;
            }
        }
        return result;
    }
    /// Works on reversed bits.
    [[nodiscard]] static constexpr std::uint32_t Scramble(std::uint32_t x, std::uint32_t seed) {
        x += seed;
        x ^= x * 0x6c50b47cU;
        x ^= x * 0xb82f1e52U;
        x ^= x * 0xc7afe638U;
        x ^= x * 0x8d22f6e6U;
        return x;
    }
    [[nodiscard]] static constexpr float ToFloat(std::uint32_t x) { return static_cast<float>(x >> 8U) * 0x1p-24F; }

    std::uint32_t seed_;
    std::uint32_t index_;
    std::uint32_t pair_ = 0;
};

/// Three directions at right angles, with `n` as the third.
struct Frame {
    Vec3f t;
    Vec3f b;
    Vec3f n;

    explicit Frame(const Vec3f& normal) : n(normal) {
        const float sign = std::copysign(1.0F, n.z);
        const float a = -1.0F / (sign + n.z);
        const float c = n.x * n.y * a;
        t = {1.0F + sign * n.x * n.x * a, sign * c, -sign * n.x};
        b = {c, sign + n.y * n.y * a, -n.y};
    }
    [[nodiscard]] Vec3f ToLocal(const Vec3f& v) const { return {Dot(v, t), Dot(v, b), Dot(v, n)}; }
    [[nodiscard]] Vec3f ToWorld(const Vec3f& v) const { return t * v.x + b * v.y + n * v.z; }
};

/// More often near the middle, as light falls on a surface.
[[nodiscard]] inline Vec3f SampleCosine(const std::array<float, 2>& u) {
    const float r = std::sqrt(u[0]);
    const float phi = 2.0F * kPi * u[1];
    return {r * std::cos(phi), r * std::sin(phi), std::sqrt(std::max(0.0F, 1.0F - u[0]))};
}

/// Prefers the way that is more likely to find this light (power heuristic).
[[nodiscard]] constexpr float Balance(float a, float b) {
    const float square = a * a;
    return square / (square + b * b);
}

} // namespace spark3d::render
