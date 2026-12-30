#pragma once

#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/ifc_document.hpp"

#include <filesystem>
#include <string>

namespace spark3d::bim {

/// Pure headless C++20 ASCII DXF R12 2D Drawing Exporter (zero Qt, zero GPLv2 deps).
/// Produces CAD-compatible DXF files with semantic layers (A-WALL, A-DOOR, A-GLAZ,
/// S-COLS, S-BEAM, S-GRID, M-DUCT, P-PIPE, A-ANNO).
class DxfExporter {
public:
    /// Exports a 2D Floor Plan for `levelGlobalId` to ASCII DXF R12.
    [[nodiscard]] static Result<std::string> ExportFloorPlanDxf(
        const IfcDocument& doc,
        const std::string& levelGlobalId);

    /// Exports a vertical Building Section sliced along `cutAxis` ('X' or 'Y').
    [[nodiscard]] static Result<std::string> ExportSectionDxf(
        const IfcDocument& doc,
        char cutAxis,
        double cutPositionMeters);

    /// Exports an exterior orthographic Building Elevation to ASCII DXF R12.
    [[nodiscard]] static Result<std::string> ExportElevationDxf(
        const IfcDocument& doc,
        ElevationDirection direction);

    [[nodiscard]] static Result<bool> WriteDxfFile(
        const std::string& dxfContent,
        const std::filesystem::path& outputPath);
};

} // namespace spark3d::bim
