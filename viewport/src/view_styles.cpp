#include "view_styles.hpp"

#include <vtkActor.h>
#include <vtkImageData.h>
#include <vtkNew.h>
#include <vtkShaderProperty.h>
#include <vtkTexture.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <random>
#include <string>
#include <vector>

namespace spark3d::viewport {

namespace {

constexpr const char* kLight = "//VTK::Light::Impl";

/// `toEye` is 1 where a face is seen squarely, and `lit` 1 where it faces a lamp at the upper left.
const std::string kStart = "//VTK::Light::Impl\n"
                           "  vec3 styleNormal = normalize(normalVCVSOutput);\n"
                           "  float toEye = abs(styleNormal.z);\n"
                           "  float lit = 0.5 + 0.5 * dot(styleNormal, normalize(vec3(-0.45, 0.65, 0.62)));\n"
                           "  vec2 at = gl_FragCoord.xy;\n";

/// Noise that is smooth over `size` pixels, as a function of `at`.
const std::string kNoise = "float styleHash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }\n"
                           "float styleNoise(vec2 p) {\n"
                           "  vec2 i = floor(p);\n"
                           "  vec2 f = fract(p);\n"
                           "  f = f * f * (3.0 - 2.0 * f);\n"
                           "  return mix(mix(styleHash(i), styleHash(i + vec2(1.0, 0.0)), f.x),\n"
                           "             mix(styleHash(i + vec2(0.0, 1.0)), styleHash(i + vec2(1.0, 1.0)), f.x), f.y);\n"
                           "}\n";

std::string ShaderOf(FaceLook look) {
    switch (look) {
    case FaceLook::Watercolor:
        // Washes of paint in a few steps, thicker at the border of a surface, with uneven pigment.
        return kStart +
               "  float wash = lit + 0.12 * (styleNoise(at / 60.0) - 0.5) + 0.05 * (styleNoise(at / 17.0) - 0.5);\n"
               "  float steps = floor(wash * 4.0) / 4.0;\n"
               "  float soft = smoothstep(0.0, 0.35, fract(wash * 4.0));\n"
               "  float tone = mix(steps - 0.25, steps, soft);\n"
               "  float rim = smoothstep(0.35, 0.05, toEye);\n"
               "  float thick = clamp(0.92 - 0.72 * tone + 0.22 * rim + 0.16 * (styleNoise(at / 34.0) - 0.5) +\n"
               "                      0.07 * (styleNoise(at / 2.6) - 0.5), 0.12, 0.95);\n"
               // Paint lets the paper through where it is thin.
               "  vec3 deep = diffuseColor * diffuseColor * vec3(0.62, 0.80, 1.04);\n"
               "  gl_FragData[0] = vec4(clamp(mix(vec3(0.968, 0.953, 0.914), deep, thick), 0.0, 1.0), opacity);\n";
    case FaceLook::Pencil:
        // Hatching: more directions of strokes, the darker the face.
        return kStart +
               "  float shake = 0.55 * styleNoise(at / 55.0) + 0.12 * styleNoise(at / 6.0);\n"
               "  float shade = 1.0 - lit;\n"
               "  float hatch = 0.0;\n"
               "  float strokeA = abs(fract((at.x + at.y) / 9.0 + shake) - 0.5) * 2.0;\n"
               "  float strokeB = abs(fract((at.x - 0.6 * at.y) / 8.0 + shake) - 0.5) * 2.0;\n"
               "  float strokeC = abs(fract((0.25 * at.x + at.y) / 7.0 + shake) - 0.5) * 2.0;\n"
               "  hatch += smoothstep(1.0 - 1.1 * clamp(shade - 0.16, 0.0, 0.6), 1.0, strokeA);\n"
               "  hatch += smoothstep(1.0 - 1.2 * clamp(shade - 0.36, 0.0, 0.6), 1.0, strokeB);\n"
               "  hatch += smoothstep(1.0 - 1.2 * clamp(shade - 0.56, 0.0, 0.6), 1.0, strokeC);\n"
               "  float lead = 0.55 + 0.45 * styleNoise(at / 1.7);\n"
               "  vec3 sheet = mix(vec3(0.975, 0.968, 0.945), diffuseColor, 0.06);\n"
               "  gl_FragData[0] = vec4(mix(sheet, vec3(0.27, 0.28, 0.31), clamp(0.85 * hatch * lead, 0.0, 0.85)), opacity);\n";
    case FaceLook::Technical:
        // Warm light and cool shade, so that no face gets dark enough to hide a line.
        return kStart +
               "  vec3 cool = vec3(0.56, 0.66, 0.82) * 0.62 + 0.38 * diffuseColor;\n"
               "  vec3 warm = vec3(1.0, 0.985, 0.94) * 0.72 + 0.28 * diffuseColor;\n"
               "  float shine = pow(clamp(lit, 0.0, 1.0), 42.0);\n"
               "  gl_FragData[0] = vec4(clamp(mix(cool, warm, smoothstep(0.12, 0.95, lit)) + 0.14 * shine, 0.0, 1.0), opacity);\n";
    case FaceLook::Gray:
        return "//VTK::Light::Impl\n"
               "  gl_FragData[0].rgb = vec3(dot(gl_FragData[0].rgb, vec3(0.30, 0.59, 0.11)));\n";
    case FaceLook::Plain:
    case FaceLook::None:
    case FaceLook::Realistic:
        break;
    }
    return {};
}

} // namespace

StyleParts PartsOf(DisplayMode mode) noexcept {
    switch (mode) {
    case DisplayMode::ShadedWithEdges: return {FaceLook::Plain, true, false, HiddenLines::None, false};
    case DisplayMode::Shaded: return {};
    case DisplayMode::Wireframe: return {FaceLook::None, false, true, HiddenLines::Solid, false};
    case DisplayMode::Realistic: return {FaceLook::Realistic, false, false, HiddenLines::None, false};
    case DisplayMode::ShadedWithHiddenEdges: return {FaceLook::Plain, false, true, HiddenLines::Dashed, false};
    case DisplayMode::WireframeWithHiddenEdges: return {FaceLook::None, false, true, HiddenLines::Dashed, false};
    case DisplayMode::WireframeVisibleEdges: return {FaceLook::None, false, true, HiddenLines::None, false};
    case DisplayMode::Monochrome: return {FaceLook::Gray, false, false, HiddenLines::None, false};
    case DisplayMode::Watercolor: return {FaceLook::Watercolor, false, false, HiddenLines::None, true};
    case DisplayMode::SketchIllustration: return {FaceLook::Pencil, false, true, HiddenLines::None, true};
    case DisplayMode::TechnicalIllustration: return {FaceLook::Technical, false, true, HiddenLines::None, false};
    }
    return {};
}

void ShadeFaces(vtkActor* actor, FaceLook look) {
    auto* shaders = actor->GetShaderProperty();
    shaders->ClearFragmentShaderReplacement(kLight, true);
    shaders->ClearFragmentShaderReplacement("//VTK::CustomUniforms::Dec", true);
    if (const std::string code = ShaderOf(look); !code.empty()) {
        shaders->AddFragmentShaderReplacement("//VTK::CustomUniforms::Dec", true, "//VTK::CustomUniforms::Dec\n" + kNoise, false);
        shaders->AddFragmentShaderReplacement(kLight, true, code, false);
    }
}

vtkSmartPointer<vtkTexture> MakePaper() {
    constexpr int kSize = 512;
    std::mt19937 random(7);
    std::uniform_real_distribution<double> spread(-1.0, 1.0);
    std::vector<double> grain(static_cast<std::size_t>(kSize) * kSize);
    std::generate(grain.begin(), grain.end(), [&]() { return spread(random); });
    // Each round makes the grain coarser. Blots of several sizes look like pressed paper.
    std::vector<double> sum(grain.size(), 0.0);
    const auto at = [&](const std::vector<double>& from, int x, int y) {
        return from[static_cast<std::size_t>((y + kSize) % kSize) * kSize + static_cast<std::size_t>((x + kSize) % kSize)];
    };
    double weight = 1.0;
    for (const int reach : {1, 2, 5}) {
        std::vector<double> next(grain.size());
        for (int y = 0; y < kSize; ++y) {
            for (int x = 0; x < kSize; ++x) {
                next[static_cast<std::size_t>(y) * kSize + static_cast<std::size_t>(x)] =
                    0.25 * (at(grain, x - reach, y) + at(grain, x + reach, y) + at(grain, x, y - reach) + at(grain, x, y + reach));
            }
        }
        grain = std::move(next);
        for (std::size_t i = 0; i < sum.size(); ++i) {
            sum[i] += weight * grain[i];
        }
        weight *= 1.8;
    }
    vtkNew<vtkImageData> image;
    image->SetDimensions(kSize, kSize, 1);
    image->AllocateScalars(VTK_UNSIGNED_CHAR, 3);
    constexpr std::array<double, 3> kPaper{247.0, 243.0, 233.0};
    auto* pixel = static_cast<unsigned char*>(image->GetScalarPointer());
    for (const double value : sum) {
        for (const double base : kPaper) {
            *pixel++ = static_cast<unsigned char>(std::clamp(base + 4.0 * value, 0.0, 255.0));
        }
    }
    auto texture = vtkSmartPointer<vtkTexture>::New();
    texture->SetInputData(image);
    texture->InterpolateOn();
    return texture;
}

} // namespace spark3d::viewport
