#pragma once

#include "spark3d/bim/scene_model.hpp"

#include <filesystem>
#include <string>

namespace spark3d::bim {

/// Pure headless C++20 ASCII glTF 2.0 Exporter (zero Qt, zero external deps).
/// Produces self-contained `.gltf` files with embedded base64 vertex/index buffers
/// for instant web / Three.js / Windows 3D Viewer preview.
class GltfExporter {
public:
    [[nodiscard]] static Result<std::string> ExportSceneGltfJson(const RenderScene& scene);

    [[nodiscard]] static Result<bool> WriteGltfFile(
        const std::string& gltfJson,
        const std::filesystem::path& outputPath);
};

} // namespace spark3d::bim
