#include "path_tracer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

// Follows light from the camera back to its sources.
namespace spark3d::render {

namespace {

constexpr int kMostBounces = 12;
constexpr int kMostSteps = 32;       // Also counts straight ways through glass
constexpr float kMirrorLike = 0.2F;  // Rougher surfaces see lamps through glass without its distortion
constexpr float kBrightest = 12.0F;  // Of light after the first bounce. Keeps single dots from lighting up

float Smooth(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

} // namespace

Ink InkAt(const Picture& picture, double u, double v) {
    static const std::array<float, 256> kLinear = []() {
        std::array<float, 256> table{};
        for (std::size_t i = 0; i < table.size(); ++i) {
            table[i] = SrgbToLinear(static_cast<float>(i) / 255.0F);
        }
        return table;
    }();
    if (picture.width <= 0 || picture.height <= 0 ||
        picture.rgba.size() < 4 * static_cast<std::size_t>(picture.width) * static_cast<std::size_t>(picture.height)) {
        return {};
    }
    const double x = u * picture.width - 0.5;
    const double y = (1.0 - v) * picture.height - 0.5;
    const double left = std::floor(x);
    const double top = std::floor(y);
    Ink ink;
    for (int i = 0; i < 4; ++i) {
        const int column = std::clamp(static_cast<int>(left) + i % 2, 0, picture.width - 1);
        const int row = std::clamp(static_cast<int>(top) + i / 2, 0, picture.height - 1);
        const double share = (i % 2 == 0 ? 1.0 - (x - left) : x - left) * (i / 2 == 0 ? 1.0 - (y - top) : y - top);
        const auto* pixel = picture.rgba.data() + 4 * (static_cast<std::size_t>(row) * static_cast<std::size_t>(picture.width) + static_cast<std::size_t>(column));
        const float weight = static_cast<float>(share) * static_cast<float>(pixel[3]) / 255.0F;
        ink.color += Vec3f{kLinear[pixel[0]], kLinear[pixel[1]], kLinear[pixel[2]]} * weight;
        ink.opacity += weight;
    }
    if (ink.opacity > 0.0F) {
        ink.color = ink.color / ink.opacity; // See-through pixels have no color.
    }
    return ink;
}

std::vector<std::shared_ptr<const Mesh>> MeshesOf(const Scene& scene) {
    std::vector<std::shared_ptr<const Mesh>> meshes;
    for (const auto& object : scene.objects) {
        meshes.push_back(object.mesh);
    }
    return meshes;
}

PreparedScene::PreparedScene(Scene scene) : impl_(std::make_unique<Impl>(std::move(scene), nullptr)) {}

PreparedScene::PreparedScene(Scene scene, const PreparedScene& earlier)
    : impl_(std::make_unique<Impl>(std::move(scene), earlier.impl_.get())) {}

PreparedScene::~PreparedScene() = default;

Sight Tracer::Follow(Ray ray, float pictureY, Sampler& random) const {
    Sight sight;
    Vec3f carried = kWhite;
    float density = 0.0F;    // Of the last direction. Zero after a mirror or glass
    bool direct = true;      // Nothing but glass and the invisible floor so far
    bool seen = false;       // Something stands in the way of the backdrop
    bool noGround = false;
    bool bends = false;      // Glass bends the light even though `density` is set
    Vec3f origin = ray.from; // Where the light last left a surface or changed its direction
    int bounces = 0;
    for (int step = 0; step < kMostSteps; ++step) {
        const Hit hit = s_.geometry->FirstHit(ray, kFar);
        const float ground = noGround ? kFar : s_.ToGround(ray);
        noGround = false;
        if (!s_.lamps.Empty() && !direct) {
            sight.light += Capped(carried * s_.lamps.Along(ray, std::min(ground, hit.distance), origin, density), bounces);
        }
        if (ground < hit.distance) {
            const Vec3f point = ray.from + ray.direction * ground;
            const float away = std::sqrt((point.x - center_.x) * (point.x - center_.x) + (point.y - center_.y) * (point.y - center_.y));
            const bool faded = random.Next() < Smooth(6.0F * radius_, 16.0F * radius_, away);
            if (!faded && s_.scene.ground == Ground::Shadow) {
                if (direct) {
                    AddShadow(point, carried, pictureY, ray.direction, random, sight);
                    return sight;
                }
            } else if (!faded) {
                const Vec3f up{0.0F, 0.0F, 1.0F};
                const Surface surface = SurfaceAt(s_.scene.groundMaterial, point, up, up, random.Next());
                seen = true;
                if (direct) {
                    sight.opacity = 1.0F;
                }
                if (bounces == 0) {
                    sight.color = surface.color;
                    sight.normal = up;
                }
                if (!Continue(surface, up, point, bounces, ray, carried, density, bends, random, sight)) {
                    return sight;
                }
                origin = ray.from;
                direct = false;
                continue;
            }
            ray.from = point;
            noGround = true;
            continue;
        }
        if (!hit.found) {
            AddFarLight(ray.direction, carried, density, direct, seen, bounces, pictureY, sight);
            return sight;
        }

        const Geometry::Place place = s_.geometry->PlaceOf(ray, hit);
        const Material& material = s_.MaterialAt(place);
        const bool fromBehind = Dot(ray.direction, place.flatNormal) > 0.0F;
        const Vec3f flat = fromBehind ? -place.flatNormal : place.flatNormal;
        Vec3f normal = s_.edges->Bend(place);
        if (fromBehind) {
            normal = -normal;
        }
        const Vec3f out = -ray.direction;
        normal = TowardViewer(normal, flat, out);
        Surface surface = SurfaceAt(material, place.point, normal, flat, random.Next());
        if (!s_.scene.objects[place.mesh].decals.empty()) {
            Print(s_.InkOn(place), surface);
        }
        if (bounces == 0) {
            sight.color = surface.transmission > 0.0F ? kWhite : surface.color;
            sight.normal = surface.coat > 0.0F ? surface.coatNormal : surface.normal;
        }
        const bool glass = surface.transmission > 0.0F && (surface.transmission >= 1.0F || random.Next() < surface.transmission);
        if (glass) {
            if (fromBehind) {
                carried *= Through(material, hit.distance);
            }
            if (density > 0.0F && !bends) {
                // On its way from a rough surface light passes straight through, as in LightFrom.
                carried = carried * (1.0F - GlassReflection(std::abs(Dot(out, normal)), surface.ior));
                ray.from = place.point - flat * offset_;
                continue;
            }
            seen = seen || !direct;
            // One after the other: compilers differ in which argument of a call they work out first.
            const float choice = random.Next();
            const Bounce bounce = SampleGlass(surface, out, fromBehind, choice, random.Next2());
            if (!bounce.valid || ++bounces > kMostBounces) {
                return sight;
            }
            if (direct) {
                sight.opacity = std::max(sight.opacity, 0.15F);
            }
            carried *= bounce.weight;
            density = 0.0F;
            ray = {place.point + flat * (Dot(bounce.direction, flat) > 0.0F ? offset_ : -offset_), bounce.direction};
            origin = ray.from;
            continue;
        }
        seen = true;
        if (direct) {
            sight.opacity = 1.0F;
        }
        sight.light += Capped(carried * surface.glow, bounces);
        if (!Continue(surface, flat, place.point, bounces, ray, carried, density, bends, random, sight)) {
            return sight;
        }
        origin = ray.from;
        direct = false;
    }
    return sight;
}

void Tracer::Print(const Ink& ink, Surface& surface) {
    const float bare = 1.0F - ink.opacity;
    surface.color = Mix(surface.color, ink.color, ink.opacity);
    surface.metallic *= bare;
    surface.transmission *= bare;
    surface.glow *= Vec3f{bare, bare, bare};
    surface.roughness = Mix(surface.roughness, std::max(surface.roughness, 0.35F), ink.opacity);
}

Vec3f Tracer::Through(const Material& m, float distance) {
    const float power = distance / std::max(1.0e-3F, m.tintDepth);
    return {std::pow(std::max(1.0e-4F, m.color.x), power), std::pow(std::max(1.0e-4F, m.color.y), power),
            std::pow(std::max(1.0e-4F, m.color.z), power)};
}

Vec3f Tracer::TowardViewer(const Vec3f& normal, const Vec3f& flat, const Vec3f& out) {
    const float cosine = Dot(normal, out);
    if (cosine > 0.12F) {
        return normal;
    }
    const Vec3f turned = Normalized(normal + out * (0.14F - cosine));
    return Dot(turned, flat) > 0.0F ? turned : flat;
}

Vec3f Tracer::Capped(const Vec3f& light, int bounces) {
    const float most = MaxOf(light);
    return bounces == 0 || most <= kBrightest ? light : light * (kBrightest / most);
}

Vec3f Tracer::LightFrom(const Vec3f& point, const Vec3f& direction, bool throughGlass, float distance) const {
    Ray ray{point, direction};
    if (!s_.hasGlass || !throughGlass) {
        return s_.geometry->IsBlocked(ray, distance) ? Vec3f{} : kWhite;
    }
    Vec3f left = kWhite;
    for (int i = 0; i < kMostSteps; ++i) {
        const Hit hit = s_.geometry->FirstHit(ray, distance == kFar ? kFar : distance - Dot(ray.from - point, direction));
        if (!hit.found) {
            return left;
        }
        const Geometry::Place place = s_.geometry->PlaceOf(ray, hit);
        const Material& material = s_.MaterialAt(place);
        if (material.transmission <= 0.0F) {
            return {};
        }
        const float toNormal = Dot(direction, place.normal);
        left = left * ((1.0F - s_.InkOn(place).opacity) * material.transmission * (1.0F - GlassReflection(std::abs(toNormal), material.ior)));
        if (Dot(direction, place.flatNormal) > 0.0F) {
            left *= Through(material, hit.distance);
        }
        ray.from = place.point + direction * offset_;
    }
    return {};
}

bool Tracer::Continue(const Surface& surface, const Vec3f& flat, const Vec3f& point, int& bounces, Ray& ray, Vec3f& carried,
                      float& density, bool& bends, Sampler& random, Sight& sight) const {
    const Vec3f out = -ray.direction;
    const Vec3f start = point + flat * offset_;
    const float sharpest = surface.coat > 0.0F ? std::min(surface.coatRoughness, surface.roughness) : surface.roughness;
    const bool mirror = s_.hasGlass && sharpest < kMirrorLike && surface.metallic > 0.5F;

    const auto lamp = s_.environment->Pick(random.Next2());
    if (lamp.density > 0.0F && Dot(lamp.direction, flat) > 0.0F && !UnderGround(start, lamp.direction)) {
        float other = 0.0F;
        const Vec3f share = Reflect(surface, out, lamp.direction, other);
        if (MaxOf(share) > 0.0F) {
            const Vec3f clear = LightFrom(start, lamp.direction, !mirror);
            if (MaxOf(clear) > 0.0F) {
                sight.light += Capped(carried * share * lamp.light * clear * (Balance(lamp.density, other) / lamp.density), bounces);
            }
        }
    }

    if (!s_.lamps.Empty()) {
        const float which = random.Next();
        const auto lit = s_.lamps.Pick(start, which, random.Next2());
        const bool below = s_.scene.ground == Ground::Surface && s_.ToGround({start, lit.direction}) < lit.distance;
        if (lit.density > 0.0F && Dot(lit.direction, flat) > 0.0F && !below) {
            float other = 0.0F;
            const Vec3f share = Reflect(surface, out, lit.direction, other);
            if (MaxOf(share) > 0.0F) {
                const Vec3f clear = LightFrom(start, lit.direction, !mirror, lit.distance);
                sight.light += Capped(carried * share * lit.light * clear * (Balance(lit.density, other) / lit.density), bounces);
            }
        }
    }

    if (++bounces > kMostBounces) {
        return false;
    }
    const float choice = random.Next(); // First, as above.
    const Bounce bounce = SampleReflection(surface, out, choice, random.Next2());
    if (!bounce.valid) {
        return false;
    }
    Vec3f next = bounce.direction;
    const float height = Dot(next, flat);
    // A bent normal can send light into the part. It would meet the surface once more and leave.
    const bool folded = height <= 0.0F;
    if (folded) {
        next = Normalized(next - flat * (2.0F * height - 1.0e-3F));
    }
    carried *= bounce.weight;
    if (bounces > 3) {
        const float chance = std::min(0.95F, MaxOf(carried));
        if (random.Next() >= chance) {
            return false;
        }
        carried = carried / chance;
    }
    // The lamps above are never picked for a folded way, so it counts in full.
    density = folded ? 0.0F : bounce.density;
    bends = mirror;
    ray = {start, next};
    return true;
}

void Tracer::AddFarLight(const Vec3f& direction, const Vec3f& carried, float density, bool direct, bool seen, int bounces, float pictureY,
                         Sight& sight) const {
    if (direct && !seen && s_.scene.backdrop != Backdrop::Surroundings) {
        if (s_.scene.backdrop == Backdrop::Color) {
            sight.backdrop += carried * s_.BackdropAt(pictureY);
        }
        return;
    }
    const float share = density > 0.0F ? Balance(density, s_.environment->Density(direction)) : 1.0F;
    const Vec3f light = carried * s_.environment->Light(direction) * share;
    sight.light += Capped(light, bounces);
    if (direct) {
        sight.opacity = 1.0F;
    }
}

void Tracer::AddShadow(const Vec3f& point, const Vec3f& carried, float pictureY, const Vec3f& direction, Sampler& random, Sight& sight) const {
    const Vec3f start = point + Vec3f{0.0F, 0.0F, offset_};
    const auto lamp = s_.environment->Pick(random.Next2());
    const auto fromLamps = s_.lamps.OnLevelGround(point);
    float whole = Luminance(s_.environment->OnLevelGround());
    for (const auto& light : fromLamps) {
        whole += Luminance(light);
    }
    whole = std::max(1.0e-6F, whole);
    Vec3f lit;
    if (!fromLamps.empty()) {
        // Beside the beam of a spot there is next to no light, but no shadow either.
        const float rest = 0.02F;
        whole += rest;
        lit = kWhite * (rest / whole);
    }
    if (lamp.density > 0.0F && lamp.direction.z > 0.0F) {
        lit += LightFrom(start, lamp.direction, true) * (Luminance(lamp.light) * lamp.direction.z / (lamp.density * whole));
    }
    if (!fromLamps.empty()) {
        const auto spread = random.Next2();
        for (std::size_t i = 0; i < fromLamps.size(); ++i) {
            if (const float light = Luminance(fromLamps[i]); light > 0.0F) {
                const auto ray = s_.lamps.Toward(i, start, spread);
                lit += LightFrom(start, ray.direction, true, ray.distance) * (light / whole);
            }
        }
    }
    switch (s_.scene.backdrop) {
    case Backdrop::Color: sight.backdrop += carried * lit * s_.BackdropAt(pictureY); break;
    case Backdrop::Surroundings: sight.light += carried * lit * s_.environment->Light(direction); break;
    case Backdrop::Transparent: break;
    }
    // Single values may be negative. Their average is not.
    sight.opacity = s_.scene.backdrop == Backdrop::Transparent && sight.opacity == 0.0F ? 1.0F - Luminance(lit) : 1.0F;
}

} // namespace spark3d::render
