#include "noise.hpp"

#include <cmath>

namespace spark3d::render {

/// Smooth random values from 0 to 1, about one hill per unit of length.
float Noise(const Vec3f& p) {
    const Vec3f low{std::floor(p.x), std::floor(p.y), std::floor(p.z)};
    const auto x = static_cast<int>(low.x);
    const auto y = static_cast<int>(low.y);
    const auto z = static_cast<int>(low.z);
    const auto fade = [](float t) { return t * t * t * (t * (t * 6.0F - 15.0F) + 10.0F); };
    const Vec3f f{fade(p.x - low.x), fade(p.y - low.y), fade(p.z - low.z)};
    const auto line = [&](int dy, int dz) { return Mix(Unit(CellHash(x, y + dy, z + dz)), Unit(CellHash(x + 1, y + dy, z + dz)), f.x); };
    return Mix(Mix(line(0, 0), line(1, 0), f.y), Mix(line(0, 1), line(1, 1), f.y), f.z);
}

/// Noise with ever finer detail.
float Rough(Vec3f p, int layers) {
    float sum = 0.0F;
    float weight = 0.5F;
    float total = 0.0F;
    for (int i = 0; i < layers; ++i) {
        sum += weight * Noise(p);
        total += weight;
        weight *= 0.5F;
        p = p * 2.03F + Vec3f{17.1F, 5.3F, 9.7F};
    }
    return sum / total;
}

} // namespace spark3d::render
