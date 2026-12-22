#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class vtkProperty;
class vtkRenderer;

namespace spark3d::viewport {

struct PbrMaterialSpec {
    std::string id;
    std::string displayName;
    std::array<double, 3> baseColorRgb{0.76, 0.80, 0.85};
    double metallic = 0.0;
    double roughness = 0.5;
    double opacity = 1.0;
    double coatStrength = 0.0;
    double coatRoughness = 0.1;
    std::string group; // "Metal", "Plastic", "Paint" and so on
};

enum class LightingPreset {
    StudioNeutral,
    WarmShowroom,
    HighContrastLab,
    OutdoorHdri,
};

enum class LodLevel {
    Full,
    Medium,
    Coarse,
    Culled,
};

struct InstanceLodInput {
    std::string instanceId;
    std::array<double, 3> center{};
    double boundingRadius = 10.0;
    std::uint32_t fullVertexCount = 0;
};

struct InstanceLodDecision {
    std::string instanceId;
    LodLevel level = LodLevel::Full;
    double linearDeflection = 0.1;
    std::size_t estimatedTriangles = 0;
};

/// The finishes that a model can have in the 3D view, in Desktop and Tablet mode, sorted by group
/// after the most common ones. The ids are the same as in the renderer for photorealistic pictures.
[[nodiscard]] const std::vector<PbrMaterialSpec>& GetMaterialPresets();
[[nodiscard]] const PbrMaterialSpec* FindMaterialPreset(std::string_view id);

/// Configures a VTK actor property for Physically Based Rendering (PBR).
void ApplyPbrMaterial(vtkProperty* prop, const PbrMaterialSpec& mat);

/// Enables VTK image-based lighting (IBL) with a synthesized HDRI environment texture
/// driving vtkRenderer's vtkPBRIrradianceTexture / environment lighting pipeline.
void ConfigureHdriEnvironment(vtkRenderer* renderer, LightingPreset preset);

/// Selects a Level-of-Detail tier and recommended tessellation deflection based on
/// camera distance, bounding sphere radius, and frustum visibility.
[[nodiscard]] LodLevel ComputeLodLevel(
    double cameraDistance,
    double boundingRadius,
    bool inFrustum = true) noexcept;

/// Batch LOD + background multi-threaded workload planner for 200+ assembly instances.
/// Runs across worker threads with zero retained global state (no leaks).
[[nodiscard]] std::vector<InstanceLodDecision> EvaluateAssemblyLodParallel(
    const std::vector<InstanceLodInput>& instances,
    const std::array<double, 3>& cameraPos,
    std::size_t workerThreads = 4);

} // namespace spark3d::viewport
