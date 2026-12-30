#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <string>

namespace spark3d::bim {

/// Pure headless C++20 Additional Export & Fingerprinting Utilities (zero Qt).
class BimMeshReports {
public:
    [[nodiscard]] static std::string ExportSceneMtl(const RenderScene& scene);
    [[nodiscard]] static std::string ExportSceneAsciiStl(const RenderScene& scene);
    [[nodiscard]] static std::string ExportElementsJsonl(const IfcDocument& doc);
    [[nodiscard]] static std::string GenerateMarkdownReport(const IfcDocument& doc);
    [[nodiscard]] static std::string ComputeModelFingerprintHex(const IfcDocument& doc);
};

} // namespace spark3d::bim
