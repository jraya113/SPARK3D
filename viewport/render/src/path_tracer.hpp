#pragma once

#include "environment.hpp"
#include "geometry.hpp"
#include "lamps.hpp"
#include "sampling.hpp"
#include "spark3d/render/renderer.hpp"
#include "surface.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

// Private to viewport/render: follows light through a scene.
namespace spark3d::render {

inline constexpr float kFar = std::numeric_limits<float>::max();
inline constexpr float kDegree = kPi / 180.0F;
inline constexpr Vec3f kWhite{1.0F, 1.0F, 1.0F};

/// A picture at one point, between its pixels. `u` and `v` count from the lower left corner.
struct Ink {
    Vec3f color;
    float opacity = 0.0F;
};

Ink InkAt(const Picture& picture, double u, double v);
std::vector<std::shared_ptr<const Mesh>> MeshesOf(const Scene& scene);

struct PreparedScene::Impl {
    Scene scene;
    std::shared_ptr<const Geometry> geometry;
    std::shared_ptr<const Environment> environment;
    std::shared_ptr<const EdgeRounding> edges;
    Lamps lamps;
    bool hasGlass = false;
    std::vector<std::vector<const Material*>> faceMaterials; // By object and face. Null for the object's own

    explicit Impl(Scene wanted, const Impl* earlier) : scene(std::move(wanted)), lamps(scene.lamps) {
        const bool sameShapes = earlier && earlier->geometry->Shows(scene.objects);
        geometry = sameShapes ? earlier->geometry : std::make_shared<const Geometry>(MeshesOf(scene));
        environment = earlier && earlier->environment->Shows(scene) ? earlier->environment : std::make_shared<const Environment>(scene);
        edges = sameShapes && earlier->scene.edgeRadius == scene.edgeRadius
                    ? earlier->edges
                    : std::make_shared<const EdgeRounding>(*geometry, scene.objects, scene.edgeRadius);
        for (const auto& object : scene.objects) {
            hasGlass = hasGlass || object.material.transmission > 0.0F;
            auto& own = faceMaterials.emplace_back();
            for (const auto& [face, material] : object.faceMaterials) {
                hasGlass = hasGlass || material.transmission > 0.0F;
                const auto index = static_cast<std::size_t>(std::max(0, face));
                own.resize(std::max(own.size(), index + 1), nullptr);
                own[index] = own[index] ? own[index] : &material;
            }
        }
    }

    [[nodiscard]] const Material& MaterialAt(const Geometry::Place& place) const {
        const auto& own = faceMaterials[place.mesh];
        const auto face = static_cast<std::size_t>(place.face);
        return place.face >= 0 && face < own.size() && own[face] ? *own[face] : scene.objects[place.mesh].material;
    }

    /// What the pictures on a face add up to at this place.
    [[nodiscard]] Ink InkOn(const Geometry::Place& place) const {
        Ink all;
        for (const auto& decal : scene.objects[place.mesh].decals) {
            if (!decal.picture || std::find(decal.faces.begin(), decal.faces.end(), place.face) == decal.faces.end()) {
                continue;
            }
            const auto wide = [](const Vec3f& v) { return kernel::Vec3{v.x, v.y, v.z}; };
            const auto at = kernel::OnPicture(decal.place, wide(place.point), wide(place.normal));
            if (!at) {
                continue;
            }
            Ink ink = InkAt(*decal.picture, at->u, at->v);
            ink.opacity *= decal.opacity;
            const float opacity = ink.opacity + all.opacity * (1.0F - ink.opacity);
            if (opacity > 0.0F) {
                all.color = Mix(all.color, ink.color, ink.opacity / opacity);
                all.opacity = opacity;
            }
        }
        return all;
    }

    /// Where a ray meets the floor, or kFar. The floor can only be seen from above.
    [[nodiscard]] float ToGround(const Ray& ray) const {
        if (scene.ground == Ground::None || ray.direction.z >= -1.0e-6F || ray.from.z <= scene.groundHeight) {
            return kFar;
        }
        return (scene.groundHeight - ray.from.z) / ray.direction.z;
    }

    /// The part of the backdrop that a direction of the camera shows. `y` runs from 0 at the
    /// bottom of the picture to 1.
    [[nodiscard]] Vec3f BackdropAt(float y) const { return Mix(scene.backdropBottom, scene.backdropTop, y); }
};

/// The camera, ready to send rays.
class Lens {
public:
    Lens(const Camera& camera, float aspect, float sceneRadius) : camera_(camera), aspect_(aspect) {
        ahead_ = Normalized(camera.target - camera.position);
        if (Dot(ahead_, ahead_) < 0.5F) {
            ahead_ = {0.0F, 1.0F, 0.0F};
        }
        right_ = Cross(ahead_, camera.up);
        if (Dot(right_, right_) < 1.0e-8F) {
            right_ = Cross(ahead_, std::abs(ahead_.z) < 0.9F ? Vec3f{0.0F, 0.0F, 1.0F} : Vec3f{0.0F, 1.0F, 0.0F});
        }
        right_ = Normalized(right_);
        up_ = Cross(right_, ahead_);
        half_ = std::tan(0.5F * std::clamp(camera.viewAngle, 1.0F, 150.0F) * kDegree);
        focus_ = camera.focusDistance > 0.0F ? camera.focusDistance : std::max(1.0e-3F, Length(camera.target - camera.position));
        if (camera.aperture > 0.0F && !camera.parallel) {
            // A 35 mm camera: its picture is 24 mm high.
            opening_ = 12.0F / half_ / (2.0F * camera.aperture);
        }
        retreat_ = camera.parallel ? 4.0F * sceneRadius : 0.0F; // Parallel rays start in front of everything
    }

    /// `x` and `y` run from -1 to 1, to the right and up.
    [[nodiscard]] Ray Toward(float x, float y, const std::array<float, 2>& u) const {
        if (camera_.parallel) {
            const float half = 0.5F * camera_.parallelHeight;
            return {camera_.position + right_ * (x * half * aspect_) + up_ * (y * half) - ahead_ * retreat_, ahead_};
        }
        const Vec3f way = ahead_ + right_ * (x * half_ * aspect_) + up_ * (y * half_);
        if (opening_ <= 0.0F) {
            return {camera_.position, Normalized(way)};
        }
        const float r = opening_ * std::sqrt(u[0]);
        const float phi = 2.0F * kPi * u[1];
        const Vec3f from = right_ * (r * std::cos(phi)) + up_ * (r * std::sin(phi));
        return {camera_.position + from, Normalized(way * focus_ - from)};
    }
    [[nodiscard]] float Depth(const Vec3f& point) const { return Dot(point - camera_.position, ahead_); }

private:
    Camera camera_;
    float aspect_;
    Vec3f ahead_;
    Vec3f right_;
    Vec3f up_;
    float half_ = 1.0F;
    float focus_ = 1.0F;
    float opening_ = 0.0F;
    float retreat_ = 0.0F;
};

/// What one ray brings back.
struct Sight {
    Vec3f light;          // Of the scene. Goes through the tone curve
    Vec3f backdrop;       // Of a plain backdrop, whose colors stay as they were chosen
    float opacity = 0.0F;
    Vec3f color{1.0F, 1.0F, 1.0F}; // Of the first surface, with its normal
    Vec3f normal;
};

class Tracer {
public:
    explicit Tracer(const PreparedScene::Impl& scene)
        : s_(scene), offset_(2.0e-5F * scene.geometry->Radius() + 1.0e-5F), center_(scene.geometry->Center()), radius_(scene.geometry->Radius()) {}

    [[nodiscard]] Sight Follow(Ray ray, float pictureY, Sampler& random) const;

private:
    /// Puts ink on a surface. A clear coat stays on top of it.
    static void Print(const Ink& ink, Surface& surface);

    /// Light after `distance` inside tinted material.
    static Vec3f Through(const Material& m, float distance);

    /// A bent normal may point away from the viewer near an outline. This turns it back.
    static Vec3f TowardViewer(const Vec3f& normal, const Vec3f& flat, const Vec3f& out);

    static Vec3f Capped(const Vec3f& light, int bounces);

    /// How much light comes through to a point from something at this distance.
    [[nodiscard]] Vec3f LightFrom(const Vec3f& point, const Vec3f& direction, bool throughGlass, float distance = kFar) const;

    /// Adds the light of the lamps on an opaque surface and picks where to look next. False when
    /// the way ends here.
    bool Continue(const Surface& surface, const Vec3f& flat, const Vec3f& point, int& bounces, Ray& ray, Vec3f& carried,
                  float& density, bool& bends, Sampler& random, Sight& sight) const;

    /// Lamps below the horizon don't shine through a visible floor.
    [[nodiscard]] bool UnderGround(const Vec3f& from, const Vec3f& direction) const {
        return s_.scene.ground == Ground::Surface && direction.z < 0.0F && from.z > s_.scene.groundHeight;
    }

    void AddFarLight(const Vec3f& direction, const Vec3f& carried, float density, bool direct, bool seen, int bounces, float pictureY,
                     Sight& sight) const;

    /// The invisible floor: the backdrop, darker where the parts keep the light away.
    void AddShadow(const Vec3f& point, const Vec3f& carried, float pictureY, const Vec3f& direction, Sampler& random, Sight& sight) const;

    const PreparedScene::Impl& s_;
    float offset_;
    Vec3f center_;
    float radius_;
};

} // namespace spark3d::render
