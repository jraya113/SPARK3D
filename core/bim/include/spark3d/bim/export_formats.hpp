#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::bim {

/// Pure headless C++20 Interoperability Exporters (zero Qt, zero external deps):
/// - COBie-style Space & Component CSVs for Facilities Management handoff
/// - GeoJSON footprint export for GIS / site viewers
/// - Binary STL 3D-print massing exporter
class BimExportFormats {
public:
    [[nodiscard]] static std::string ExportCobieSpacesCsv(const IfcDocument& doc);
    [[nodiscard]] static std::string ExportCobieComponentsCsv(const IfcDocument& doc);
    [[nodiscard]] static std::string ExportFootprintGeoJson(
        const IfcDocument& doc,
        double originLon = -73.9857,
        double originLat = 40.7484);
    [[nodiscard]] static std::vector<std::uint8_t> ExportSceneBinaryStl(const RenderScene& scene);
    [[nodiscard]] static Result<bool> WriteBinaryFile(
        const std::vector<std::uint8_t>& bytes,
        const std::filesystem::path& outputPath);
};

} // namespace spark3d::bim
