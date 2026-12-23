#pragma once

#include "spark3d/render/scene.hpp"

#include <array>
#include <vector>

namespace spark3d::render {

/// Light from far away, from every direction. All light of a scene comes from here, except for
/// lamps and surfaces that glow.
class Environment {
public:
    explicit Environment(const Scene& scene);

    /// Whether `scene` asks for the same light.
    [[nodiscard]] bool Shows(const Scene& scene) const;

    [[nodiscard]] Vec3f Light(const Vec3f& direction) const;
    struct Sample {
        Vec3f direction;
        Vec3f light;
        float density = 0.0F; // Per solid angle
    };
    /// Bright directions come up more often.
    [[nodiscard]] Sample Pick(const std::array<float, 2>& u) const;
    [[nodiscard]] float Density(const Vec3f& direction) const;
    /// The light that falls on a level surface with nothing around it.
    [[nodiscard]] const Vec3f& OnLevelGround() const { return level_; }

private:
    [[nodiscard]] std::array<float, 2> PlaceOf(const Vec3f& direction) const;
    [[nodiscard]] Vec3f DirectionAt(float u, float v) const;
    void PrepareSampling();

    Lighting lighting_;
    std::shared_ptr<const Image> photo_;
    float turn_ = 0.0F;
    float strength_ = 1.0F;
    float sunHeight_ = 0.0F;

    Image map_;
    std::vector<float> rows_;    // Running sums, height + 1
    std::vector<float> columns_; // Running sums of each row, width + 1 each
    float total_ = 0.0F;
    Vec3f level_{};
};

} // namespace spark3d::render
