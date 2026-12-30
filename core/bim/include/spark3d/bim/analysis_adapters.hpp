#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <filesystem>
#include <string>

namespace spark3d::bim {

/// Out-of-process building analysis deck generators (Stage B).
/// Zero copyleft linking: OpenSees, EnergyPlus, and Radiance run strictly
/// as external CLI binaries or inside Docker worker containers.
class BuildingAnalysisAdapters {
public:
    /// Generates an OpenSees (.tcl) 3D elastic frame & modal analysis script
    /// from structural Columns and Beams inside `doc`.
    [[nodiscard]] static Result<std::string> GenerateOpenSeesTcl(
        const IfcDocument& doc,
        double youngModulusPa = 2.0e11,
        double sectionAreaM2 = 0.009,
        double inertiaM4 = 8.3e-5);

    /// Generates an EnergyPlus (.idf) starter thermal model from Spaces,
    /// Walls, Roofs, and Windows inside `doc`.
    [[nodiscard]] static Result<std::string> GenerateEnergyPlusIdf(
        const IfcDocument& doc,
        double heatingSetpointC = 21.0,
        double coolingSetpointC = 24.0);

    /// Generates a Radiance (.rad) daylighting geometry & material scene
    /// from architectural elements and glazing inside `doc`.
    [[nodiscard]] static Result<std::string> GenerateRadianceRad(
        const IfcDocument& doc);

    [[nodiscard]] static Result<bool> WriteTextFile(
        const std::string& content,
        const std::filesystem::path& outputPath);
};

} // namespace spark3d::bim
