#include "spark3d/render/renderer.hpp"

#include "denoiser.hpp"
#include "environment.hpp"
#include "geometry.hpp"
#include "lamps.hpp"
#include "sampling.hpp"
#include "smoothing.hpp"
#include "surface.hpp"

#include <algorithm>
#include <array>
#include <barrier>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace spark3d::render {

namespace {

constexpr float kFar = std::numeric_limits<float>::max();
constexpr float kDegree = kPi / 180.0F;
constexpr int kTile = 32;
constexpr int kMostBounces = 12;
constexpr int kMostSteps = 32;       // Also counts straight ways through glass
constexpr float kMirrorLike = 0.2F;  // Rougher surfaces see lamps through glass without its distortion
constexpr float kBrightest = 12.0F;  // Of light after the first bounce. Keeps single dots from lighting up

constexpr Vec3f kWhite{1.0F, 1.0F, 1.0F};

float Smooth(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

/// A picture at one point, between its pixels. `u` and `v` count from the lower left corner.
struct Ink {
    Vec3f color;
    float opacity = 0.0F;
};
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

} // namespace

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

PreparedScene::PreparedScene(Scene scene) : impl_(std::make_unique<Impl>(std::move(scene), nullptr)) {}
PreparedScene::PreparedScene(Scene scene, const PreparedScene& earlier)
    : impl_(std::make_unique<Impl>(std::move(scene), earlier.impl_.get())) {}
PreparedScene::~PreparedScene() = default;

namespace {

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

    [[nodiscard]] Sight Follow(Ray ray, float pictureY, Sampler& random) const {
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

private:
    /// Puts ink on a surface. A clear coat stays on top of it.
    static void Print(const Ink& ink, Surface& surface) {
        const float bare = 1.0F - ink.opacity;
        surface.color = Mix(surface.color, ink.color, ink.opacity);
        surface.metallic *= bare;
        surface.transmission *= bare;
        surface.glow *= Vec3f{bare, bare, bare};
        surface.roughness = Mix(surface.roughness, std::max(surface.roughness, 0.35F), ink.opacity);
    }

    /// Light after `distance` inside tinted material.
    static Vec3f Through(const Material& m, float distance) {
        const float power = distance / std::max(1.0e-3F, m.tintDepth);
        return {std::pow(std::max(1.0e-4F, m.color.x), power), std::pow(std::max(1.0e-4F, m.color.y), power),
                std::pow(std::max(1.0e-4F, m.color.z), power)};
    }

    /// A bent normal may point away from the viewer near an outline. This turns it back.
    static Vec3f TowardViewer(const Vec3f& normal, const Vec3f& flat, const Vec3f& out) {
        const float cosine = Dot(normal, out);
        if (cosine > 0.12F) {
            return normal;
        }
        const Vec3f turned = Normalized(normal + out * (0.14F - cosine));
        return Dot(turned, flat) > 0.0F ? turned : flat;
    }

    static Vec3f Capped(const Vec3f& light, int bounces) {
        const float most = MaxOf(light);
        return bounces == 0 || most <= kBrightest ? light : light * (kBrightest / most);
    }

    /// How much light comes through to a point from something at this distance.
    [[nodiscard]] Vec3f LightFrom(const Vec3f& point, const Vec3f& direction, bool throughGlass, float distance = kFar) const {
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

    /// Adds the light of the lamps on an opaque surface and picks where to look next. False when
    /// the way ends here.
    bool Continue(const Surface& surface, const Vec3f& flat, const Vec3f& point, int& bounces, Ray& ray, Vec3f& carried,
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

    /// Lamps below the horizon don't shine through a visible floor.
    [[nodiscard]] bool UnderGround(const Vec3f& from, const Vec3f& direction) const {
        return s_.scene.ground == Ground::Surface && direction.z < 0.0F && from.z > s_.scene.groundHeight;
    }

    void AddFarLight(const Vec3f& direction, const Vec3f& carried, float density, bool direct, bool seen, int bounces, float pictureY,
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

    /// The invisible floor: the backdrop, darker where the parts keep the light away.
    void AddShadow(const Vec3f& point, const Vec3f& carried, float pictureY, const Vec3f& direction, Sampler& random, Sight& sight) const {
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

    const PreparedScene::Impl& s_;
    float offset_;
    Vec3f center_;
    float radius_;
};

Vec3f WithTone(Vec3f c, const ToneSettings& settings) {
    c = c * std::exp2(settings.exposure);
    switch (settings.tone) {
    case Tone::Straight: return c;
    case Tone::Film: {
        const auto curve = [](float x) {
            // An S curve with its middle at 18 % gray.
            const float t = std::pow(std::max(0.0F, x) / 0.18F, 1.25F);
            return t / (t + 4.2F) * 1.04F;
        };
        const Vec3f single{curve(c.x), curve(c.y), curve(c.z)};
        return single;
    }
    case Tone::Natural: break;
    }
    // Khronos "PBR Neutral": materials keep their color up to 80 %, and highlights fade to white.
    constexpr float kStart = 0.8F - 0.04F;
    constexpr float kFade = 0.15F;
    const float least = std::min(c.x, std::min(c.y, c.z));
    const float shift = least < 0.08F ? least - 6.25F * least * least : 0.04F;
    c = c - Vec3f{shift, shift, shift};
    const float peak = MaxOf(c);
    if (peak < kStart) {
        return c;
    }
    constexpr float kRoom = 1.0F - kStart;
    const float softened = 1.0F - kRoom * kRoom / (peak + kRoom - kStart);
    c = c * (softened / peak);
    const float toWhite = 1.0F - 1.0F / (kFade * (peak - softened) + 1.0F);
    return Mix(c, Vec3f{softened, softened, softened}, toWhite);
}

/// How many stops make the picture as bright as the eye would see it. For each pixel, it gets the brightness and how much of
/// it is not background. The average is one of the logarithms, so that a bright window does not count for more than its size.
float ExposureFor(const std::vector<std::pair<float, float>>& pixels) {
    constexpr float kMiddle = 0.24F; // Of the finished picture, between gray and white walls
    double sum = 0.0;
    double weight = 0.0;
    for (const auto& [brightness, share] : pixels) {
        sum += static_cast<double>(share * std::log2(std::max(1.0e-5F, brightness)));
        weight += static_cast<double>(share);
    }
    return weight > 0.0 ? std::clamp(std::log2(kMiddle) - static_cast<float>(sum / weight), -4.0F, 10.0F) : 0.0F;
}

struct Pixel {
    Vec3f light;
    Vec3f backdrop;
    float opacity = 0.0F;
    float squares = 0.0F;      // Of the brightness, to judge the grain
    float shadeSquares = 0.0F; // The same for the backdrop, or for the opacity without one
    Vec3f color;
    Vec3f normal;
};

} // namespace

struct Renderer::Impl {
    std::shared_ptr<const PreparedScene> scene;
    RenderSize size;
    int wanted = 0;
    std::vector<Pixel> sums;

    mutable std::mutex mutex; // For what follows
    std::vector<Pixel> shown;
    int shownPasses = 0;
    std::condition_variable finished;
    int working = 0;

    std::atomic<int> done{0};
    std::atomic<bool> running{false};
    std::atomic<bool> stop{false};
    std::vector<std::thread> threads;

    void Join() {
        for (auto& thread : threads) {
            thread.join();
        }
        threads.clear();
    }
};

Renderer::Renderer() : impl_(std::make_unique<Impl>()) {}

Renderer::~Renderer() {
    Stop();
}

void Renderer::Stop() {
    impl_->stop = true;
    impl_->Join();
    impl_->running = false;
}

void Renderer::Wait() {
    impl_->Join();
}

int Renderer::PassesDone() const noexcept {
    return impl_->done;
}
int Renderer::PassesWanted() const noexcept {
    return impl_->wanted;
}
bool Renderer::IsRunning() const noexcept {
    return impl_->running;
}

void Renderer::Start(std::shared_ptr<const PreparedScene> scene, const Camera& camera, RenderSize size, int passes) {
    Stop();
    Impl& r = *impl_;
    r.scene = std::move(scene);
    r.size = {std::max(1, size.width), std::max(1, size.height)};
    r.wanted = std::max(1, passes);
    r.sums.assign(static_cast<std::size_t>(r.size.width) * static_cast<std::size_t>(r.size.height), {});
    r.done = 0;
    r.stop = false;
    r.running = true;
    const int count = std::max(1, static_cast<int>(std::thread::hardware_concurrency()) - 1);
    {
        const std::lock_guard lock(r.mutex);
        r.shownPasses = 0;
        r.working = count;
    }

    struct Shared {
        std::atomic<int> nextTile{0};
        int pass = 0;
        bool over = false;
        std::chrono::steady_clock::time_point lastShown{};
    };
    auto shared = std::make_shared<Shared>();
    // Runs on one thread while the others wait, after each pass.
    const auto endPass = [&r, shared]() noexcept {
        if (r.stop) {
            shared->over = true;
            return;
        }
        ++shared->pass;
        shared->nextTile = 0;
        shared->over = shared->pass >= r.wanted;
        const auto now = std::chrono::steady_clock::now();
        if (shared->over || shared->pass == 1 || now - shared->lastShown > std::chrono::milliseconds(200)) {
            const std::lock_guard lock(r.mutex);
            r.shown = r.sums;
            r.shownPasses = shared->pass;
            shared->lastShown = now;
        }
        r.done = shared->pass;
    };
    auto barrier = std::make_shared<std::barrier<decltype(endPass)>>(count, endPass);

    const auto work = [&r, shared, barrier, camera]() {
        const PreparedScene::Impl& prepared = r.scene->Get();
        const float width = static_cast<float>(r.size.width);
        const float height = static_cast<float>(r.size.height);
        const Lens lens(camera, width / height, prepared.geometry->Radius());
        const Tracer tracer(prepared);
        const bool transparent = prepared.scene.backdrop == Backdrop::Transparent;
        const int columns = (r.size.width + kTile - 1) / kTile;
        const int tiles = columns * ((r.size.height + kTile - 1) / kTile);
        while (!shared->over) {
            for (int tile = shared->nextTile++; tile < tiles && !r.stop; tile = shared->nextTile++) {
                const int left = tile % columns * kTile;
                const int top = tile / columns * kTile;
                for (int y = top; y < std::min(top + kTile, r.size.height); ++y) {
                    for (int x = left; x < std::min(left + kTile, r.size.width); ++x) {
                        const int index = y * r.size.width + x;
                        Sampler random(static_cast<std::uint32_t>(index), static_cast<std::uint32_t>(shared->pass));
                        const auto tent = [](float u) { return u < 0.5F ? std::sqrt(2.0F * u) - 1.0F : 1.0F - std::sqrt(2.0F - 2.0F * u); };
                        const auto place = random.Next2();
                        const float px = (static_cast<float>(x) + 0.5F + tent(place[0])) / width;
                        const float py = (static_cast<float>(y) + 0.5F + tent(place[1])) / height;
                        const Ray ray = lens.Toward(2.0F * px - 1.0F, 1.0F - 2.0F * py, random.Next2());
                        const Sight sight = tracer.Follow(ray, std::clamp(1.0F - py, 0.0F, 1.0F), random);
                        Pixel& pixel = r.sums[static_cast<std::size_t>(index)];
                        const float sum = sight.light.x + sight.light.y + sight.light.z;
                        if (std::isfinite(sum)) {
                            pixel.light += sight.light;
                            pixel.backdrop += sight.backdrop;
                            pixel.opacity += sight.opacity;
                            const float brightness = Luminance(sight.light);
                            pixel.squares += brightness * brightness;
                            const float shade = transparent ? sight.opacity : Luminance(sight.backdrop);
                            pixel.shadeSquares += shade * shade;
                            pixel.color += sight.color;
                            pixel.normal += sight.normal;
                        }
                    }
                }
            }
            barrier->arrive_and_wait();
        }
        const std::lock_guard lock(r.mutex);
        if (--r.working == 0) {
            r.running = false;
            r.finished.notify_all();
        }
    };
    for (int i = 0; i < count; ++i) {
        r.threads.emplace_back(work);
    }
}

Picture Renderer::Snapshot(const ToneSettings& tone) const {
    const Impl& r = *impl_;
    std::vector<Pixel> sums;
    int passes = 0;
    {
        const std::lock_guard lock(r.mutex);
        if (r.shownPasses == 0) {
            return {};
        }
        sums = r.shown;
        passes = r.shownPasses;
    }
    const float scale = 1.0F / static_cast<float>(passes);
    const PreparedScene::Impl& prepared = r.scene->Get();
    const bool transparent = prepared.scene.backdrop == Backdrop::Transparent;
    const auto factsOf = [&](const auto& lightOf, const auto& squaresOf, bool colored) {
        std::vector<PixelFacts> facts(sums.size());
        std::transform(sums.begin(), sums.end(), facts.begin(), [&](const Pixel& pixel) {
            const Vec3f light = lightOf(pixel) * scale;
            const float mean = Luminance(light);
            // With a single pass nothing is known about the grain, so it could be anything.
            const float variance = passes < 2 ? mean * mean : std::max(0.0F, squaresOf(pixel) * scale - mean * mean) / static_cast<float>(passes - 1);
            return PixelFacts{light, variance, colored ? pixel.color * scale : kWhite, pixel.normal * scale};
        });
        return facts;
    };
    std::vector<PixelFacts> facts = factsOf([](const Pixel& p) { return p.light; }, [](const Pixel& p) { return p.squares; }, true);
    if (!tone.smooth || !Denoise(facts, r.size.width, r.size.height)) {
        RemoveDots(facts, r.size.width, r.size.height, passes);
        if (tone.smooth) {
            RemoveGrain(facts, r.size.width, r.size.height);
        }
    }
    if (tone.smooth) {
        // The backdrop is grainy in the shadow on an invisible floor, and where glass shows it.
        if ((prepared.scene.ground == Ground::Shadow || prepared.hasGlass) && prepared.scene.backdrop != Backdrop::Surroundings) {
            const auto shades = factsOf([transparent](const Pixel& p) { return transparent ? kWhite * p.opacity : p.backdrop; },
                                        [](const Pixel& p) { return p.shadeSquares; }, false);
            auto smooth = shades;
            if (!Denoise(smooth, r.size.width, r.size.height)) {
                RemoveGrain(smooth, r.size.width, r.size.height);
            }
            for (std::size_t i = 0; i < sums.size(); ++i) {
                if (transparent) {
                    sums[i].opacity = smooth[i].light.x / scale;
                } else {
                    sums[i].backdrop = smooth[i].light / scale;
                }
            }
        }
    }
    ToneSettings used = tone;
    if (tone.automatic) {
        std::vector<std::pair<float, float>> seen(sums.size());
        std::transform(sums.begin(), sums.end(), facts.begin(), seen.begin(),
                       [scale](const Pixel& sum, const PixelFacts& fact) { return std::pair{Luminance(fact.light), sum.opacity * scale}; });
        used.exposure += ExposureFor(seen);
    }
    Picture picture{r.size.width, r.size.height, {}};
    picture.rgba.resize(4 * sums.size());
    for (std::size_t i = 0; i < sums.size(); ++i) {
        Vec3f c = WithTone(facts[i].light, used) + sums[i].backdrop * scale;
        const float opacity = transparent ? std::clamp(sums[i].opacity * scale, 0.0F, 1.0F) : 1.0F;
        if (transparent) {
            c = opacity > 0.0F ? c / opacity : Vec3f{};
        }
        const auto toByte = [](float v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0F, 1.0F) * 255.0F + 0.5F); };
        picture.rgba[4 * i] = toByte(LinearToSrgb(std::max(0.0F, c.x)));
        picture.rgba[4 * i + 1] = toByte(LinearToSrgb(std::max(0.0F, c.y)));
        picture.rgba[4 * i + 2] = toByte(LinearToSrgb(std::max(0.0F, c.z)));
        picture.rgba[4 * i + 3] = toByte(opacity);
    }
    return picture;
}

std::optional<Picture> RenderPicture(std::shared_ptr<const PreparedScene> scene, const Camera& camera, RenderSize size, int passes,
                                     const ToneSettings& tone, const std::atomic<bool>* cancel, const std::function<void(int)>& progress) {
    Renderer renderer;
    renderer.Start(std::move(scene), camera, size, passes);
    int reported = -1;
    while (renderer.IsRunning()) {
        if (cancel && *cancel) {
            return std::nullopt;
        }
        if (progress && renderer.PassesDone() != reported) {
            reported = renderer.PassesDone();
            progress(reported);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    renderer.Wait();
    if (cancel && *cancel) {
        return std::nullopt;
    }
    return renderer.Snapshot(tone);
}

std::optional<PickedFace> PickInPicture(const PreparedScene& scene, const Camera& camera, double aspect, double x, double y) {
    const PreparedScene::Impl& prepared = scene.Get();
    Camera sharp = camera;
    sharp.aperture = 0.0F;
    const Lens lens(sharp, static_cast<float>(aspect), prepared.geometry->Radius());
    const Ray ray = lens.Toward(static_cast<float>(2.0 * x - 1.0), static_cast<float>(1.0 - 2.0 * y), {0.5F, 0.5F});
    const Hit hit = prepared.geometry->FirstHit(ray, kFar);
    if (!hit.found) {
        return std::nullopt;
    }
    const auto place = prepared.geometry->PlaceOf(ray, hit);
    return PickedFace{prepared.geometry->MeshAt(place.mesh).bodyId, place.face, place.point, lens.Depth(place.point)};
}

} // namespace spark3d::render
