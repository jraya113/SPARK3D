#include "surface.hpp"

#include <cstdint>

namespace spark3d::render {

namespace {

float Smooth(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

std::uint32_t CellHash(int x, int y, int z) {
    return HashOf(HashOf(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)), static_cast<std::uint32_t>(z));
}
float Unit(std::uint32_t hash) { return static_cast<float>(hash >> 8U) * 0x1p-24F; }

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

struct Grain {
    float distance = 0.0F; // To the nearest center
    float border = 0.0F;   // How much farther the next one is
    std::uint32_t hash = 0;
};
/// Splits space into irregular grains of about one unit.
Grain GrainAt(const Vec3f& p) {
    const Vec3f low{std::floor(p.x), std::floor(p.y), std::floor(p.z)};
    float nearest = 1.0e9F;
    float second = 1.0e9F;
    Grain grain;
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dz = -1; dz <= 1; ++dz) {
                const std::uint32_t h = CellHash(static_cast<int>(low.x) + dx, static_cast<int>(low.y) + dy, static_cast<int>(low.z) + dz);
                const Vec3f center{low.x + static_cast<float>(dx) + Unit(HashOf(h, 1)), low.y + static_cast<float>(dy) + Unit(HashOf(h, 2)),
                                   low.z + static_cast<float>(dz) + Unit(HashOf(h, 3))};
                const float distance = Length(p - center);
                if (distance < nearest) {
                    second = nearest;
                    nearest = distance;
                    grain.hash = h;
                } else {
                    second = std::min(second, distance);
                }
            }
        }
    }
    grain.distance = nearest;
    grain.border = second - nearest;
    return grain;
}

/// Tilts the normal as if the surface had these heights. `height` takes a point, and `step` is
/// the size of its finest detail.
template <typename Height>
Vec3f Bumped(const Vec3f& normal, const Vec3f& p, float step, float strength, const Height& height) {
    const float here = height(p);
    const Vec3f slope{height(p + Vec3f{step, 0.0F, 0.0F}) - here, height(p + Vec3f{0.0F, step, 0.0F}) - here,
                      height(p + Vec3f{0.0F, 0.0F, step}) - here};
    const Vec3f along = slope - normal * Dot(slope, normal);
    return Normalized(normal - along * (strength / step));
}

/// The axis that the surface faces most: 0, 1 or 2.
int Facing(const Vec3f& n) {
    const Vec3f a{std::abs(n.x), std::abs(n.y), std::abs(n.z)};
    return a.z >= a.x && a.z >= a.y ? 2 : a.x >= a.y ? 0 : 1;
}

struct Flat {
    float u = 0.0F;
    float v = 0.0F;
    Vec3f right;
    Vec3f up;
};
/// The point on a picture that is laid on along an axis.
Flat LaidOn(const Vec3f& p, int axis) {
    switch (axis) {
    case 0: return {p.y, p.z, {0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F}};
    case 1: return {p.x, p.z, {1.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F}};
    default: return {p.x, p.y, {1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}};
    }
}

Vec3f InPicture(const Image& image, float u, float v) {
    const float x = (u - std::floor(u)) * static_cast<float>(image.width) - 0.5F;
    const float y = (1.0F - (v - std::floor(v))) * static_cast<float>(image.height) - 0.5F;
    const float left = std::floor(x);
    const float top = std::floor(y);
    const auto wrap = [](int i, int n) { return ((i % n) + n) % n; };
    const int x0 = wrap(static_cast<int>(left), image.width);
    const int y0 = wrap(static_cast<int>(top), image.height);
    const int x1 = wrap(x0 + 1, image.width);
    const int y1 = wrap(y0 + 1, image.height);
    return Mix(Mix(image.At(x0, y0), image.At(x1, y0), x - left), Mix(image.At(x0, y1), image.At(x1, y1), x - left), y - top);
}

void ApplyPattern(const Material& m, const Vec3f& point, Surface& s) {
    const float size = std::max(1.0e-3F, m.patternSize);
    const float depth = m.patternDepth;
    const Vec3f p = point / size;
    switch (m.pattern) {
    case Pattern::None: return;
    case Pattern::Brushed: {
        // Level faces are brushed along X, upright ones along the horizon, as on a lathe.
        const int facing = Facing(s.normal);
        constexpr float kLong = 0.02F;
        const Vec3f q = facing == 2 ? Vec3f{p.x * kLong, p.y, p.z} : Vec3f{p.x * kLong, p.y * kLong, p.z};
        const Vec3f across = facing == 2 ? Vec3f{0.0F, 1.0F, 0.0F} : Vec3f{0.0F, 0.0F, 1.0F};
        const float tilt = (Noise(q * 3.0F) + Noise(q * 7.3F) + Noise(q * 15.1F) - 1.5F) * 0.30F * depth;
        s.normal = Normalized(s.normal + across * tilt);
        s.roughness = std::clamp(s.roughness * (0.85F + 0.3F * Noise(q * 2.0F)), 0.02F, 1.0F);
        return;
    }
    case Pattern::Cast: {
        s.normal = Bumped(s.normal, p, 0.15F, 0.55F * depth, [](const Vec3f& q) { return Rough(q, 3); });
        const float stain = Rough(p * 0.23F, 3);
        s.color = s.color * (1.0F + 0.6F * depth * depth * (stain - 0.5F));
        s.roughness = std::clamp(s.roughness + 0.4F * depth * (stain - 0.5F), 0.05F, 1.0F);
        return;
    }
    case Pattern::Orange:
        s.normal = Bumped(s.normal, p, 0.2F, 0.05F * depth, [](const Vec3f& q) { return Noise(q); });
        s.coatNormal = s.normal;
        return;
    case Pattern::Flakes: {
        const Grain grain = GrainAt(p);
        const Vec3f lean{Unit(HashOf(grain.hash, 7)) - 0.5F, Unit(HashOf(grain.hash, 8)) - 0.5F, Unit(HashOf(grain.hash, 9)) - 0.5F};
        s.normal = Normalized(s.normal + lean * (0.55F * depth));
        s.color = s.color * (0.75F + 0.5F * Unit(HashOf(grain.hash, 10)));
        return;
    }
    case Pattern::Wood: {
        // Growth rings around a trunk that lies along X, a little off the part.
        const Vec3f bent = p + Vec3f{0.0F, Rough({p.x * 0.05F, p.y * 0.3F, p.z * 0.3F}, 3), Rough({p.x * 0.05F + 9.0F, p.y * 0.3F, p.z * 0.3F}, 3)} * 2.2F;
        const float ring = std::sqrt((bent.y - 3.7F) * (bent.y - 3.7F) + (bent.z + 11.0F) * (bent.z + 11.0F));
        const float inRing = ring - std::floor(ring);
        const float late = Smooth(0.35F, 0.95F, inRing) * (1.0F - Smooth(0.95F, 1.0F, inRing));
        const float fiber = Noise({p.x * 0.6F, p.y * 14.0F, p.z * 14.0F});
        const float pore = Smooth(0.72F, 0.9F, Noise({p.x * 1.1F, p.y * 24.0F, p.z * 24.0F}));
        s.color = Mix(s.color, m.patternColor, std::clamp(depth * (0.75F * late + 0.35F * (fiber - 0.5F) + 0.35F * pore), 0.0F, 1.0F));
        s.color = s.color * (0.88F + 0.24F * Rough(p * 0.15F, 2));
        s.normal = Bumped(s.normal, p, 0.03F, 0.012F * depth, [](const Vec3f& q) { return Noise({q.x * 0.6F, q.y * 14.0F, q.z * 14.0F}); });
        s.roughness = std::clamp(s.roughness + 0.15F * (fiber - 0.5F) + 0.1F * pore, 0.05F, 1.0F);
        return;
    }
    case Pattern::Concrete: {
        const float cloud = Rough(p * 0.12F, 5);
        const float sand = Noise(p * 6.0F);
        s.color = Mix(s.color, m.patternColor, std::clamp(depth * (1.6F * (cloud - 0.35F) + 0.3F * (sand - 0.5F)), 0.0F, 1.0F));
        const Grain hole = GrainAt(p * 1.6F);
        const bool isHole = Unit(HashOf(hole.hash, 4)) < 0.10F && hole.distance < 0.10F + 0.12F * Unit(HashOf(hole.hash, 5));
        if (isHole) {
            s.color = s.color * 0.55F;
        }
        s.normal = Bumped(s.normal, p, 0.08F, 0.05F * depth, [](const Vec3f& q) { return Rough(q * 2.0F, 3); });
        return;
    }
    case Pattern::Marble: {
        const Vec3f q = p + Vec3f{Rough(p * 0.7F, 4), Rough(p * 0.7F + Vec3f{5.0F, 1.0F, 8.0F}, 4), Rough(p * 0.7F + Vec3f{2.0F, 9.0F, 3.0F}, 4)} * 3.2F;
        const float wide = 1.0F - std::abs(2.0F * Noise(q * 0.45F) - 1.0F);
        const float fine = 1.0F - std::abs(2.0F * Noise(q * 1.3F + Vec3f{3.0F, 3.0F, 3.0F}) - 1.0F);
        const float vein = 0.8F * Smooth(0.86F, 1.0F, wide) + 0.35F * Smooth(0.92F, 1.0F, fine) + 0.15F * Rough(p * 0.3F, 3);
        s.color = Mix(s.color, m.patternColor, std::clamp(depth * vein, 0.0F, 1.0F));
        return;
    }
    case Pattern::Granite: {
        const Grain grain = GrainAt(p + Vec3f{1.0F, 1.0F, 1.0F} * (0.4F * Noise(p * 2.0F)));
        const float kind = Unit(HashOf(grain.hash, 6));
        const Vec3f base = s.color;
        s.color = kind < 0.28F ? m.patternColor : kind < 0.55F ? Mix(base, m.patternColor, 0.45F) : base * (0.85F + 0.4F * (kind - 0.55F));
        s.color = Mix(base, s.color, depth);
        return;
    }
    case Pattern::CarbonFiber: {
        const Flat flat = LaidOn(p, Facing(s.normal));
        const auto column = static_cast<int>(std::floor(flat.u));
        const auto line = static_cast<int>(std::floor(flat.v));
        const bool lengthwise = (((column + line) % 4) + 4) % 4 < 2;
        const float along = lengthwise ? flat.v : flat.u;
        const float across = (lengthwise ? flat.u : flat.v);
        const float inTow = 2.0F * (across - std::floor(across)) - 1.0F;
        const int shift = lengthwise ? column : line;
        float place = (along + static_cast<float>(shift)) * 0.5F;
        place = 2.0F * (place - std::floor(place)) - 1.0F;
        const Vec3f acrossDirection = lengthwise ? flat.right : flat.up;
        const Vec3f alongDirection = lengthwise ? flat.up : flat.right;
        const float thread = Noise({across * 26.0F, along * 0.4F, static_cast<float>(shift)}) - 0.5F;
        s.normal = Normalized(s.normal + acrossDirection * (depth * (0.35F * inTow + 0.9F * thread)) + alongDirection * (depth * 0.22F * place));
        s.color = s.color * (1.0F - 0.75F * Smooth(0.82F, 1.0F, std::abs(inTow)));
        return;
    }
    case Pattern::Leather: {
        const Grain grain = GrainAt(p);
        const float fold = Smooth(0.0F, 0.22F, grain.border);
        s.normal = Bumped(s.normal, p, 0.05F, 0.10F * depth, [](const Vec3f& q) { return Smooth(0.0F, 0.25F, GrainAt(q).border) + 0.3F * Noise(q * 5.0F); });
        s.color = s.color * (0.55F + 0.45F * fold) * (0.85F + 0.3F * Rough(p * 0.08F, 3));
        s.roughness = std::clamp(s.roughness + 0.2F * (1.0F - fold), 0.05F, 1.0F);
        return;
    }
    }
}

void ApplyImages(const Material& m, const Vec3f& point, float u, Surface& s) {
    const auto& images = m.images;
    if (!images.color && !images.roughness && !images.metalness && !images.normal) {
        return;
    }
    const auto weight = [](float n) { return n * n * n * n; };
    const Vec3f w{weight(s.normal.x), weight(s.normal.y), weight(s.normal.z)};
    const float choice = u * (w.x + w.y + w.z);
    const int axis = choice < w.x ? 0 : choice < w.x + w.y ? 1 : 2;
    const Flat flat = LaidOn(point / std::max(1.0e-3F, m.imageSize), axis);
    if (images.color) {
        s.color = s.color * InPicture(*images.color, flat.u, flat.v);
    }
    if (images.roughness) {
        s.roughness = std::clamp(InPicture(*images.roughness, flat.u, flat.v).x, 0.02F, 1.0F);
    }
    if (images.metalness) {
        s.metallic = std::clamp(InPicture(*images.metalness, flat.u, flat.v).x, 0.0F, 1.0F);
    }
    if (images.normal) {
        const Vec3f tilt = InPicture(*images.normal, flat.u, flat.v) * 2.0F - Vec3f{1.0F, 1.0F, 1.0F};
        s.normal = Normalized(s.normal * std::max(0.1F, tilt.z) + flat.right * tilt.x + flat.up * tilt.y);
    }
}

} // namespace

Surface SurfaceAt(const Material& material, const Vec3f& point, const Vec3f& normal, float u) {
    Surface s;
    s.color = material.color;
    s.metallic = material.metallic;
    s.roughness = material.roughness;
    s.ior = material.ior;
    s.transmission = material.transmission;
    s.coat = material.coat;
    s.coatRoughness = material.coatRoughness;
    s.glow = material.glow;
    s.normal = normal;
    s.coatNormal = normal;
    ApplyImages(material, point, u, s);
    ApplyPattern(material, point, s);
    return s;
}

} // namespace spark3d::render
