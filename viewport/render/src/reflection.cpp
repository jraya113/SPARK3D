#include "surface.hpp"

namespace spark3d::render {

namespace {

constexpr float kLeastAlpha = 0.002F;

float Fifth(float x) {
    const float square = x * x;
    return square * square * x;
}
Vec3f Schlick(const Vec3f& ahead, float cosine) { return ahead + (Vec3f{1.0F, 1.0F, 1.0F} - ahead) * Fifth(std::clamp(1.0F - cosine, 0.0F, 1.0F)); }

float AlphaOf(float roughness) { return std::max(kLeastAlpha, roughness * roughness); }

/// Tiny mirrors after Trowbridge and Reitz (GGX).
float Mirrors(float cosine, float alpha) {
    const float square = alpha * alpha;
    const float d = cosine * cosine * (square - 1.0F) + 1.0F;
    return square / (kPi * d * d);
}
float Lambda(float cosine, float alpha) {
    const float square = cosine * cosine;
    return 0.5F * (std::sqrt(1.0F + alpha * alpha * std::max(0.0F, 1.0F - square) / std::max(1.0e-8F, square)) - 1.0F);
}
float SeenFrom(float cosine, float alpha) { return 1.0F / (1.0F + Lambda(cosine, alpha)); }
float SeenFromBoth(float a, float b, float alpha) { return 1.0F / (1.0F + Lambda(a, alpha) + Lambda(b, alpha)); }

/// One of the tiny mirrors that can be seen from `out` (Heitz 2018). Local directions.
Vec3f SampleMirror(const Vec3f& out, float alpha, const std::array<float, 2>& u) {
    const Vec3f v = Normalized({alpha * out.x, alpha * out.y, out.z});
    const float level = v.x * v.x + v.y * v.y;
    const Vec3f t1 = level > 0.0F ? Vec3f{-v.y, v.x, 0.0F} / std::sqrt(level) : Vec3f{1.0F, 0.0F, 0.0F};
    const Vec3f t2 = Cross(v, t1);
    const float r = std::sqrt(u[0]);
    const float phi = 2.0F * kPi * u[1];
    const float x = r * std::cos(phi);
    const float s = 0.5F * (1.0F + v.z);
    const float y = (1.0F - s) * std::sqrt(std::max(0.0F, 1.0F - x * x)) + s * r * std::sin(phi);
    const Vec3f h = t1 * x + t2 * y + v * std::sqrt(std::max(0.0F, 1.0F - x * x - y * y));
    return Normalized({alpha * h.x, alpha * h.y, std::max(0.0F, h.z)});
}
float MirrorDensity(float outCosine, float halfCosine, float alpha) {
    return Mirrors(halfCosine, alpha) * SeenFrom(outCosine, alpha) / std::max(1.0e-6F, 4.0F * outCosine);
}

/// Light that bounces between the tiny mirrors before it leaves, which the formulas above lose.
/// The fit is by Karis, "Physically Based Shading on Mobile" (2014).
float LostLight(float cosine, float roughness) {
    const float x = 1.0F - roughness;
    const float y = 0.0425F - 0.0275F * roughness;
    const float z = 1.04F - 0.572F * roughness;
    const float w = 0.022F * roughness - 0.04F;
    const float a = std::min(x * x, std::exp2(-9.28F * cosine)) * x + y;
    const float kept = std::clamp(-1.04F * a + z + 1.04F * a + w, 0.2F, 1.0F);
    return 1.0F / kept - 1.0F;
}

struct Shares {
    Vec3f ahead; // What is reflected at a right angle
    float coat = 0.0F;
    float mirror = 0.0F;
    float diffuse = 0.0F;
};

Shares SharesOf(const Surface& s, float outCosine, float coatCosine) {
    const float f = (s.ior - 1.0F) / (s.ior + 1.0F);
    Shares shares;
    shares.ahead = Mix(Vec3f{f * f, f * f, f * f}, s.color, s.metallic);
    shares.coat = s.coat * Schlick({0.04F, 0.04F, 0.04F}, coatCosine).x;
    const float mirror = Luminance(Schlick(shares.ahead, outCosine));
    const float diffuse = (1.0F - s.metallic) * Luminance(s.color);
    const float below = (1.0F - shares.coat) / std::max(1.0e-6F, mirror + diffuse);
    shares.coat = s.coat > 0.0F ? std::max(shares.coat, 0.1F * s.coat) : 0.0F;
    shares.mirror = std::max(mirror * below, 0.05F);
    shares.diffuse = diffuse * below;
    const float sum = shares.coat + shares.mirror + shares.diffuse;
    shares.coat /= sum;
    shares.mirror /= sum;
    shares.diffuse /= sum;
    return shares;
}

} // namespace

float GlassReflection(float cosine, float ior) {
    const float sine = (1.0F - cosine * cosine) / (ior * ior);
    if (sine >= 1.0F) {
        return 1.0F;
    }
    const float inside = std::sqrt(1.0F - sine);
    const float a = (cosine - ior * inside) / (cosine + ior * inside);
    const float b = (ior * cosine - inside) / (ior * cosine + inside);
    return 0.5F * (a * a + b * b);
}

Vec3f Reflect(const Surface& s, const Vec3f& out, const Vec3f& in, float& density) {
    density = 0.0F;
    const float outCosine = Dot(out, s.normal);
    const float inCosine = Dot(in, s.normal);
    const float outCoat = Dot(out, s.coatNormal);
    const float inCoat = Dot(in, s.coatNormal);
    if (outCosine <= 0.0F || inCosine <= 0.0F || outCoat <= 0.0F || inCoat <= 0.0F) {
        return {};
    }
    const Shares shares = SharesOf(s, outCosine, outCoat);
    const Vec3f half = Normalized(out + in);
    const float toHalf = std::max(0.0F, Dot(out, half));

    const float alpha = AlphaOf(s.roughness);
    const float halfCosine = std::max(0.0F, Dot(half, s.normal));
    const Vec3f fresnel = Schlick(shares.ahead, toHalf);
    Vec3f mirror = fresnel * (Mirrors(halfCosine, alpha) * SeenFromBoth(outCosine, inCosine, alpha) / (4.0F * outCosine));
    mirror *= Vec3f{1.0F, 1.0F, 1.0F} + shares.ahead * LostLight(outCosine, s.roughness);
    density += shares.mirror * MirrorDensity(outCosine, halfCosine, alpha);

    Vec3f sum = mirror;
    if (s.metallic < 1.0F) {
        const float through = (1.0F - Luminance(Schlick(shares.ahead, outCosine))) * (1.0F - Luminance(Schlick(shares.ahead, inCosine)));
        sum += s.color * ((1.0F - s.metallic) * through * inCosine / kPi);
    }
    density += shares.diffuse * inCosine / kPi;

    if (s.coat > 0.0F) {
        const float through = (1.0F - s.coat * Schlick({0.04F, 0.04F, 0.04F}, outCoat).x) *
                              (1.0F - s.coat * Schlick({0.04F, 0.04F, 0.04F}, inCoat).x);
        const float coatAlpha = AlphaOf(s.coatRoughness);
        const float coatHalf = std::max(0.0F, Dot(half, s.coatNormal));
        const float shine = s.coat * Schlick({0.04F, 0.04F, 0.04F}, toHalf).x * Mirrors(coatHalf, coatAlpha) *
                            SeenFromBoth(outCoat, inCoat, coatAlpha) / (4.0F * outCoat);
        sum = sum * through + Vec3f{shine, shine, shine};
        density += shares.coat * MirrorDensity(outCoat, coatHalf, coatAlpha);
    }
    return sum;
}

Bounce SampleReflection(const Surface& s, const Vec3f& out, float choice, const std::array<float, 2>& u) {
    Bounce bounce;
    const float outCosine = Dot(out, s.normal);
    const float outCoat = Dot(out, s.coatNormal);
    if (outCosine <= 0.0F || outCoat <= 0.0F) {
        return bounce;
    }
    const Shares shares = SharesOf(s, outCosine, outCoat);
    if (choice < shares.diffuse) {
        bounce.direction = Frame(s.normal).ToWorld(SampleCosine(u));
    } else {
        const bool coat = choice < shares.diffuse + shares.coat;
        const Frame frame(coat ? s.coatNormal : s.normal);
        const Vec3f half = frame.ToWorld(SampleMirror(frame.ToLocal(out), AlphaOf(coat ? s.coatRoughness : s.roughness), u));
        bounce.direction = Normalized(half * (2.0F * Dot(out, half)) - out);
    }
    const Vec3f light = Reflect(s, out, bounce.direction, bounce.density);
    if (bounce.density > 0.0F) {
        bounce.weight = light / bounce.density;
        bounce.valid = true;
    }
    return bounce;
}

Bounce SampleGlass(const Surface& s, const Vec3f& out, bool leaving, float choice, const std::array<float, 2>& u) {
    Bounce bounce;
    const Frame frame(s.normal);
    const Vec3f local = frame.ToLocal(out);
    if (local.z <= 0.0F) {
        return bounce;
    }
    const float alpha = AlphaOf(s.roughness);
    const Vec3f half = SampleMirror(local, alpha, u);
    const float cosine = std::max(0.0F, Dot(local, half));
    const float ior = leaving ? 1.0F / s.ior : s.ior;
    Vec3f in;
    if (choice < GlassReflection(cosine, ior)) {
        in = half * (2.0F * cosine) - local;
        if (in.z <= 0.0F) {
            return bounce;
        }
    } else {
        const float inside = std::sqrt(std::max(0.0F, 1.0F - (1.0F - cosine * cosine) / (ior * ior)));
        in = half * (cosine / ior - inside) - local / ior;
        if (in.z >= 0.0F) {
            return bounce;
        }
    }
    const float weight = SeenFromBoth(local.z, std::abs(in.z), alpha) / SeenFrom(local.z, alpha);
    bounce.direction = Normalized(frame.ToWorld(in));
    bounce.weight = {weight, weight, weight};
    bounce.valid = true;
    return bounce;
}

} // namespace spark3d::render
