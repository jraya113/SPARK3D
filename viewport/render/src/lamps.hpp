#pragma once

#include "geometry.hpp"
#include "spark3d/render/scene.hpp"

#include <array>
#include <vector>

namespace spark3d::render {

/// The lamps that stand in a scene. Each one is a small ball that shines alike from all of its
/// surface. A lamp lights the parts and shows in reflections, but is not in the picture itself.
class Lamps {
public:
    explicit Lamps(const std::vector<Lamp>& lamps);

    [[nodiscard]] bool Empty() const noexcept { return lamps_.empty(); }

    struct Sample {
        Vec3f direction;
        float distance = 0.0F;
        Vec3f light;
        float density = 0.0F; // Per solid angle. Zero when no lamp was found
    };
    /// Picks a lamp and a direction towards it.
    [[nodiscard]] Sample Pick(const Vec3f& from, float which, const std::array<float, 2>& u) const;
    /// Picks a direction towards this lamp.
    [[nodiscard]] Sample Toward(std::size_t lamp, const Vec3f& from, const std::array<float, 2>& u) const;

    /// The light of the lamps that a ray meets before `limit`. `origin` is where the light last
    /// left a surface, and `density` how likely it went this way, or zero when it had no choice.
    [[nodiscard]] Vec3f Along(const Ray& ray, float limit, const Vec3f& origin, float density) const;

    /// The light that falls on a level surface with nothing around it, from each lamp.
    [[nodiscard]] std::vector<Vec3f> OnLevelGround(const Vec3f& point) const;

private:
    struct Ball {
        Vec3f place;
        Vec3f way; // Where a spot points
        Vec3f power; // Light per solid angle
        float radius = 1.0F;
        float outer = -2.0F; // Cosines of where the beam of a spot ends and where it starts to fade
        float inner = -2.0F;
    };
    /// How much of the light goes to this place. The edge of a beam is soft.
    [[nodiscard]] static float Beam(const Ball& ball, const Vec3f& to);
    [[nodiscard]] static float SolidAngle(const Ball& ball, const Vec3f& from);

    std::vector<Ball> lamps_;
};

} // namespace spark3d::render
