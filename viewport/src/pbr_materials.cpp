#include "spark3d/viewport/pbr_materials.hpp"

#include <vtkFloatArray.h>
#include <vtkImageData.h>
#include <vtkOpenGLRenderer.h>
#include <vtkOpenGLTexture.h>
#include <vtkPBRIrradianceTexture.h>
#include <vtkPointData.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>
#include <vtkTexture.h>

#include <algorithm>
#include <cmath>
#include <future>
#include <numbers>

namespace spark3d::viewport {

namespace {

std::array<double, 3> LightingTopColor(LightingPreset preset) noexcept {
    switch (preset) {
    case LightingPreset::StudioNeutral: return {0.95, 0.97, 1.00};
    case LightingPreset::WarmShowroom: return {1.00, 0.92, 0.80};
    case LightingPreset::HighContrastLab: return {1.00, 1.00, 1.00};
    case LightingPreset::OutdoorHdri: return {0.55, 0.78, 1.00};
    }
    return {0.95, 0.97, 1.00};
}

std::array<double, 3> LightingHorizonColor(LightingPreset preset) noexcept {
    switch (preset) {
    case LightingPreset::StudioNeutral: return {0.55, 0.60, 0.68};
    case LightingPreset::WarmShowroom: return {0.62, 0.54, 0.45};
    case LightingPreset::HighContrastLab: return {0.20, 0.24, 0.30};
    case LightingPreset::OutdoorHdri: return {0.82, 0.86, 0.90};
    }
    return {0.55, 0.60, 0.68};
}

std::array<double, 3> LightingGroundColor(LightingPreset preset) noexcept {
    switch (preset) {
    case LightingPreset::StudioNeutral: return {0.22, 0.24, 0.28};
    case LightingPreset::WarmShowroom: return {0.25, 0.22, 0.18};
    case LightingPreset::HighContrastLab: return {0.08, 0.09, 0.12};
    case LightingPreset::OutdoorHdri: return {0.28, 0.30, 0.24};
    }
    return {0.22, 0.24, 0.28};
}

vtkSmartPointer<vtkTexture> BuildProceduralHdriTexture(LightingPreset preset) {
    constexpr int kWidth = 64;
    constexpr int kHeight = 32;
    auto image = vtkSmartPointer<vtkImageData>::New();
    image->SetDimensions(kWidth, kHeight, 1);
    image->AllocateScalars(VTK_FLOAT, 3);

    const auto top = LightingTopColor(preset);
    const auto mid = LightingHorizonColor(preset);
    const auto bot = LightingGroundColor(preset);

    for (int y = 0; y < kHeight; ++y) {
        const double v = static_cast<double>(y) / static_cast<double>(kHeight - 1);
        for (int x = 0; x < kWidth; ++x) {
            const double u = static_cast<double>(x) / static_cast<double>(kWidth - 1);
            // Soft directional studio key-light lobe
            const double lobe = std::pow(
                std::max(0.0, std::cos((u - 0.25) * 2.0 * std::numbers::pi)), 12.0) *
                std::pow(std::max(0.0, std::sin(v * std::numbers::pi)), 2.0) * 1.8;

            std::array<double, 3> rgb{};
            if (v >= 0.5) {
                const double t = (v - 0.5) * 2.0;
                for (int c = 0; c < 3; ++c) rgb[c] = mid[c] * (1.0 - t) + top[c] * t + lobe;
            } else {
                const double t = v * 2.0;
                for (int c = 0; c < 3; ++c) rgb[c] = bot[c] * (1.0 - t) + mid[c] * t;
            }
            float* px = static_cast<float*>(image->GetScalarPointer(x, y, 0));
            px[0] = static_cast<float>(rgb[0]);
            px[1] = static_cast<float>(rgb[1]);
            px[2] = static_cast<float>(rgb[2]);
        }
    }

    auto tex = vtkSmartPointer<vtkTexture>::New();
    tex->SetInputData(image);
    tex->MipmapOn();
    tex->InterpolateOn();
    tex->SetColorModeToDirectScalars();
    return tex;
}

} // namespace

const std::vector<PbrMaterialSpec>& GetMaterialPresets() {
    static const std::vector<PbrMaterialSpec> kPresets = {
        {"anodized_aluminum", "Anodized Aluminum", {0.72, 0.77, 0.84}, 0.90, 0.28, 1.0, 0.2, 0.15, "Metal"},
        {"powder_coated_steel", "Powder-Coated Steel", {0.20, 0.26, 0.34}, 0.15, 0.52, 1.0, 0.35, 0.25, "Paint"},
        {"brushed_stainless", "Brushed Stainless", {0.82, 0.84, 0.86}, 0.96, 0.34, 1.0, 0.0, 0.10, "Metal"},
        {"polycarbonate", "Polycarbonate", {0.88, 0.93, 0.98}, 0.00, 0.12, 0.55, 0.60, 0.08, "Plastic"},
        {"glass", "Clear Glass", {0.92, 0.97, 1.00}, 0.00, 0.04, 0.28, 1.00, 0.02, "Glass"},
        {"aluminum_polished", "Aluminum, polished", {0.96, 0.96, 0.96}, 0.95, 0.08, 1.00, 0.00, 0.10, "Metal"},
        {"aluminum_brushed", "Aluminum, brushed", {0.94, 0.94, 0.94}, 0.95, 0.28, 1.00, 0.00, 0.10, "Metal"},
        {"aluminum_cast", "Aluminum, cast", {0.86, 0.86, 0.86}, 0.95, 0.48, 1.00, 0.00, 0.10, "Metal"},
        {"anodized_black", "Aluminum, anodized black", {0.19, 0.19, 0.20}, 0.57, 0.36, 1.00, 0.00, 0.10, "Metal"},
        {"anodized_red", "Aluminum, anodized red", {0.77, 0.14, 0.16}, 0.95, 0.32, 1.00, 0.00, 0.10, "Metal"},
        {"anodized_blue", "Aluminum, anodized blue", {0.15, 0.37, 0.77}, 0.95, 0.32, 1.00, 0.00, 0.10, "Metal"},
        {"steel_polished", "Steel, polished", {0.77, 0.78, 0.79}, 0.95, 0.07, 1.00, 0.00, 0.10, "Metal"},
        {"steel_machined", "Steel, machined", {0.77, 0.78, 0.79}, 0.95, 0.24, 1.00, 0.00, 0.10, "Metal"},
        {"steel_black_oxide", "Steel, black oxide", {0.22, 0.22, 0.23}, 0.71, 0.38, 1.00, 0.00, 0.10, "Metal"},
        {"steel_galvanized", "Steel, galvanized", {0.80, 0.81, 0.82}, 0.95, 0.36, 1.00, 0.00, 0.10, "Metal"},
        {"cast_iron", "Cast iron", {0.47, 0.47, 0.48}, 0.85, 0.55, 1.00, 0.00, 0.10, "Metal"},
        {"chrome", "Chrome", {0.77, 0.77, 0.77}, 0.95, 0.05, 1.00, 0.00, 0.10, "Metal"},
        {"nickel", "Nickel", {0.83, 0.80, 0.75}, 0.95, 0.12, 1.00, 0.00, 0.10, "Metal"},
        {"titanium", "Titanium", {0.76, 0.73, 0.70}, 0.95, 0.30, 1.00, 0.00, 0.10, "Metal"},
        {"copper", "Copper, polished", {0.98, 0.82, 0.76}, 0.95, 0.10, 1.00, 0.00, 0.10, "Metal"},
        {"copper_brushed", "Copper, brushed", {0.96, 0.80, 0.74}, 0.95, 0.28, 1.00, 0.00, 0.10, "Metal"},
        {"brass", "Brass, polished", {0.95, 0.88, 0.66}, 0.95, 0.09, 1.00, 0.00, 0.10, "Metal"},
        {"brass_brushed", "Brass, brushed", {0.93, 0.86, 0.64}, 0.95, 0.27, 1.00, 0.00, 0.10, "Metal"},
        {"bronze", "Bronze", {0.80, 0.67, 0.48}, 0.95, 0.26, 1.00, 0.00, 0.10, "Metal"},
        {"gold", "Gold", {1.00, 0.86, 0.57}, 0.95, 0.10, 1.00, 0.00, 0.10, "Metal"},
        {"silver", "Silver", {0.99, 0.98, 0.96}, 0.95, 0.09, 1.00, 0.00, 0.10, "Metal"},
        {"magnesium", "Magnesium", {0.83, 0.83, 0.82}, 0.95, 0.42, 1.00, 0.00, 0.10, "Metal"},
        {"lead", "Lead", {0.61, 0.62, 0.63}, 0.95, 0.50, 1.00, 0.00, 0.10, "Metal"},
        {"plastic_white", "Plastic, glossy white", {0.91, 0.91, 0.90}, 0.00, 0.18, 1.00, 0.00, 0.10, "Plastic"},
        {"plastic_black", "Plastic, glossy black", {0.11, 0.11, 0.12}, 0.00, 0.16, 1.00, 0.00, 0.10, "Plastic"},
        {"plastic_gray", "Plastic, gray", {0.53, 0.54, 0.55}, 0.00, 0.32, 1.00, 0.00, 0.10, "Plastic"},
        {"plastic_red", "Plastic, red", {0.81, 0.13, 0.12}, 0.00, 0.20, 1.00, 0.00, 0.10, "Plastic"},
        {"plastic_blue", "Plastic, blue", {0.10, 0.32, 0.72}, 0.00, 0.20, 1.00, 0.00, 0.10, "Plastic"},
        {"plastic_green", "Plastic, green", {0.12, 0.55, 0.27}, 0.00, 0.20, 1.00, 0.00, 0.10, "Plastic"},
        {"plastic_yellow", "Plastic, yellow", {0.91, 0.72, 0.10}, 0.00, 0.20, 1.00, 0.00, 0.10, "Plastic"},
        {"plastic_matte_white", "Plastic, matte white", {0.89, 0.89, 0.88}, 0.00, 0.55, 1.00, 0.00, 0.10, "Plastic"},
        {"plastic_matte_black", "Plastic, matte black", {0.14, 0.14, 0.15}, 0.00, 0.50, 1.00, 0.00, 0.10, "Plastic"},
        {"nylon", "Nylon", {0.88, 0.87, 0.83}, 0.00, 0.42, 1.00, 0.00, 0.10, "Plastic"},
        {"acrylic_frosted", "Acrylic, frosted", {0.96, 0.97, 0.98}, 0.00, 0.38, 0.60, 1.00, 0.30, "Plastic"},
        {"rubber_black", "Rubber, black", {0.14, 0.14, 0.14}, 0.00, 0.72, 1.00, 0.00, 0.10, "Plastic"},
        {"silicone_red", "Silicone, red", {0.75, 0.21, 0.15}, 0.00, 0.48, 1.00, 0.00, 0.10, "Plastic"},
        {"carbon_fiber", "Carbon fiber, glossy", {0.26, 0.26, 0.28}, 0.81, 0.30, 1.00, 0.80, 0.05, "Composite"},
        {"carbon_fiber_matte", "Carbon fiber, matte", {0.26, 0.26, 0.28}, 0.81, 0.36, 1.00, 0.40, 0.35, "Composite"},
        {"fiberglass", "Fiberglass", {0.68, 0.74, 0.63}, 0.00, 0.36, 1.00, 0.80, 0.05, "Composite"},
        {"paint_white", "Paint, white", {0.91, 0.91, 0.90}, 0.00, 0.45, 1.00, 0.80, 0.05, "Paint"},
        {"paint_black", "Paint, black", {0.07, 0.07, 0.08}, 0.00, 0.45, 1.00, 0.80, 0.05, "Paint"},
        {"paint_red", "Paint, red", {0.74, 0.09, 0.10}, 0.00, 0.45, 1.00, 0.80, 0.05, "Paint"},
        {"paint_blue", "Paint, blue", {0.07, 0.23, 0.58}, 0.00, 0.45, 1.00, 0.80, 0.05, "Paint"},
        {"paint_metallic_silver", "Paint, metallic silver", {0.77, 0.77, 0.79}, 0.85, 0.36, 1.00, 0.80, 0.05, "Paint"},
        {"paint_metallic_blue", "Paint, metallic blue", {0.15, 0.32, 0.63}, 0.85, 0.34, 1.00, 0.80, 0.05, "Paint"},
        {"powder_coat_black", "Powder coat, black", {0.13, 0.13, 0.14}, 0.00, 0.42, 1.00, 0.00, 0.10, "Paint"},
        {"wood_oak", "Oak", {0.72, 0.57, 0.42}, 0.00, 0.45, 1.00, 0.00, 0.10, "Wood"},
        {"wood_walnut", "Walnut", {0.44, 0.32, 0.22}, 0.00, 0.40, 1.00, 0.00, 0.10, "Wood"},
        {"wood_pine", "Pine", {0.83, 0.69, 0.52}, 0.00, 0.50, 1.00, 0.00, 0.10, "Wood"},
        {"wood_beech", "Beech", {0.79, 0.63, 0.49}, 0.00, 0.45, 1.00, 0.00, 0.10, "Wood"},
        {"plywood", "Plywood", {0.81, 0.69, 0.53}, 0.00, 0.55, 1.00, 0.00, 0.10, "Wood"},
        {"concrete", "Concrete", {0.67, 0.66, 0.65}, 0.00, 0.80, 1.00, 0.00, 0.10, "Stone"},
        {"marble_white", "Marble, white", {0.90, 0.89, 0.88}, 0.00, 0.10, 1.00, 0.00, 0.10, "Stone"},
        {"granite", "Granite", {0.68, 0.67, 0.65}, 0.00, 0.12, 1.00, 0.00, 0.10, "Stone"},
        {"ceramic_white", "Ceramic, white", {0.91, 0.90, 0.89}, 0.00, 0.35, 1.00, 0.80, 0.05, "Stone"},
        {"brick", "Brick clay", {0.63, 0.37, 0.27}, 0.00, 0.85, 1.00, 0.00, 0.10, "Stone"},
        {"plaster", "Plaster", {0.89, 0.89, 0.87}, 0.00, 0.90, 1.00, 0.00, 0.10, "Stone"},
        {"glass_green", "Glass, green", {0.46, 0.81, 0.56}, 0.00, 0.05, 0.45, 1.00, 0.03, "Glass"},
        {"glass_smoked", "Glass, smoked", {0.45, 0.45, 0.46}, 0.00, 0.05, 0.60, 1.00, 0.03, "Glass"},
        {"glass_frosted", "Glass, frosted", {0.97, 0.99, 0.98}, 0.00, 0.45, 0.55, 1.00, 0.30, "Glass"},
        {"water", "Water", {0.91, 0.97, 0.99}, 0.00, 0.05, 0.35, 1.00, 0.03, "Glass"},
        {"leather_brown", "Leather, brown", {0.52, 0.32, 0.20}, 0.00, 0.42, 1.00, 0.00, 0.10, "Other"},
        {"leather_black", "Leather, black", {0.15, 0.14, 0.14}, 0.00, 0.42, 1.00, 0.00, 0.10, "Other"},
        {"foam", "Foam", {0.35, 0.35, 0.36}, 0.00, 0.95, 1.00, 0.00, 0.10, "Other"},
        {"cork", "Cork", {0.69, 0.55, 0.40}, 0.00, 0.85, 1.00, 0.00, 0.10, "Other"},
        {"paper", "Paper", {0.91, 0.90, 0.89}, 0.00, 0.95, 1.00, 0.00, 0.10, "Other"},
    };
    return kPresets;
}

const PbrMaterialSpec* FindMaterialPreset(std::string_view id) {
    for (const auto& m : GetMaterialPresets()) {
        if (m.id == id) {
            return &m;
        }
    }
    return nullptr;
}

void ApplyPbrMaterial(vtkProperty* prop, const PbrMaterialSpec& mat) {
    if (!prop) {
        return;
    }
    prop->SetInterpolationToPBR();
    prop->SetDiffuse(1.0); // The plain look leaves a smaller share here, which would darken the color.
    prop->SetColor(mat.baseColorRgb[0], mat.baseColorRgb[1], mat.baseColorRgb[2]);
    prop->SetMetallic(std::clamp(mat.metallic, 0.0, 1.0));
    prop->SetRoughness(std::clamp(mat.roughness, 0.0, 1.0));
    prop->SetOpacity(std::clamp(mat.opacity, 0.05, 1.0));
    prop->SetCoatStrength(std::clamp(mat.coatStrength, 0.0, 1.0));
    prop->SetCoatRoughness(std::clamp(mat.coatRoughness, 0.0, 1.0));
}

void ConfigureHdriEnvironment(vtkRenderer* renderer, LightingPreset preset) {
    if (!renderer) {
        return;
    }
    auto envTex = BuildProceduralHdriTexture(preset);
    renderer->UseImageBasedLightingOn();
    renderer->SetEnvironmentTexture(envTex, true);

    if (auto* glRen = vtkOpenGLRenderer::SafeDownCast(renderer)) {
        if (auto* irr = glRen->GetEnvMapIrradiance()) {
            if (auto* glTex = vtkOpenGLTexture::SafeDownCast(envTex)) {
                irr->SetInputTexture(glTex);
                irr->SetIrradianceSize(32);
            }
        }
    }

    const auto bg = LightingHorizonColor(preset);
    const auto top = LightingTopColor(preset);
    renderer->GradientBackgroundOn();
    renderer->SetBackground(bg[0] * 0.45, bg[1] * 0.45, bg[2] * 0.45);
    renderer->SetBackground2(top[0] * 0.85, top[1] * 0.85, top[2] * 0.85);
}

LodLevel ComputeLodLevel(
    double cameraDistance,
    double boundingRadius,
    bool inFrustum) noexcept {
    if (!inFrustum) {
        return LodLevel::Culled;
    }
    const double safeR = std::max(0.01, boundingRadius);
    const double ratio = cameraDistance / safeR;
    if (ratio < 8.0) {
        return LodLevel::Full;
    }
    if (ratio < 22.0) {
        return LodLevel::Medium;
    }
    if (ratio < 60.0) {
        return LodLevel::Coarse;
    }
    return LodLevel::Culled;
}

std::vector<InstanceLodDecision> EvaluateAssemblyLodParallel(
    const std::vector<InstanceLodInput>& instances,
    const std::array<double, 3>& cameraPos,
    std::size_t workerThreads) {
    const std::size_t n = instances.size();
    std::vector<InstanceLodDecision> out(n);
    if (n == 0) {
        return out;
    }

    const std::size_t threads = std::max<std::size_t>(1, std::min(workerThreads, n));
    const std::size_t chunk = (n + threads - 1) / threads;

    auto processRange = [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            const auto& inst = instances[i];
            const double dx = inst.center[0] - cameraPos[0];
            const double dy = inst.center[1] - cameraPos[1];
            const double dz = inst.center[2] - cameraPos[2];
            const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            const LodLevel lvl = ComputeLodLevel(dist, inst.boundingRadius, true);

            InstanceLodDecision dec;
            dec.instanceId = inst.instanceId;
            dec.level = lvl;
            switch (lvl) {
            case LodLevel::Full:
                dec.linearDeflection = 0.1;
                dec.estimatedTriangles = inst.fullVertexCount > 0 ? inst.fullVertexCount : 240;
                break;
            case LodLevel::Medium:
                dec.linearDeflection = 0.35;
                dec.estimatedTriangles = inst.fullVertexCount > 0 ? inst.fullVertexCount / 3 : 80;
                break;
            case LodLevel::Coarse:
                dec.linearDeflection = 1.0;
                dec.estimatedTriangles = inst.fullVertexCount > 0 ? inst.fullVertexCount / 10 : 24;
                break;
            case LodLevel::Culled:
                dec.linearDeflection = 0.0;
                dec.estimatedTriangles = 0;
                break;
            }
            out[i] = std::move(dec);
        }
    };

    std::vector<std::future<void>> futures;
    futures.reserve(threads);
    for (std::size_t t = 0; t < threads; ++t) {
        const std::size_t begin = t * chunk;
        if (begin >= n) break;
        const std::size_t end = std::min(n, begin + chunk);
        futures.push_back(std::async(std::launch::async, processRange, begin, end));
    }
    for (auto& f : futures) {
        f.get();
    }
    return out;
}

} // namespace spark3d::viewport
