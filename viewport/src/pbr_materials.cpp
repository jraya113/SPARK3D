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
        {"anodized_aluminum", "Anodized Aluminum", {0.72, 0.77, 0.84}, 0.90, 0.28, 1.0, 0.2, 0.15},
        {"powder_coated_steel", "Powder-Coated Steel", {0.20, 0.26, 0.34}, 0.15, 0.52, 1.0, 0.35, 0.25},
        {"brushed_stainless", "Brushed Stainless", {0.82, 0.84, 0.86}, 0.96, 0.34, 1.0, 0.0, 0.10},
        {"polycarbonate", "Polycarbonate", {0.88, 0.93, 0.98}, 0.00, 0.12, 0.55, 0.60, 0.08},
        {"glass", "Clear Glass", {0.92, 0.97, 1.00}, 0.00, 0.04, 0.28, 1.00, 0.02},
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
