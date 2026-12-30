#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

struct CurtainWallResult {
    std::string groupId;
    std::size_t mullionCount = 0;
    std::size_t transomCount = 0;
    std::size_t glazingPanelCount = 0;
    std::vector<std::string> createdElementIds;
};

/// Pure C++20 advanced architectural geometry builders (zero Qt).
/// Supports arbitrary-angle walls, curved arc walls, and parametric curtain wall grids.
class AdvancedGeometryBuilder {
public:
    /// Generates an oriented 3D wall prism mesh at any horizontal angle (0..360 deg).
    [[nodiscard]] static RenderMeshNode BuildAngledWallMesh(
        const std::string& globalId,
        const std::string& name,
        const Vec3& startXY,
        const Vec3& endXY,
        double thicknessM,
        double heightM,
        double baseZ = 0.0);

    /// Generates a smooth segmented curved arc wall mesh with closed end caps.
    [[nodiscard]] static RenderMeshNode BuildCurvedWallMesh(
        const std::string& globalId,
        const std::string& name,
        const Vec3& centerXY,
        double radiusM,
        double startAngleDeg,
        double endAngleDeg,
        double thicknessM,
        double heightM,
        int segments = 16,
        double baseZ = 0.0);

    /// Adds an angled wall `IfcElement` storing exact start/end metadata in properties.
    [[nodiscard]] static Result<std::string> AddAngledWall(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& levelGlobalId,
        const Vec3& startXY,
        const Vec3& endXY,
        double thicknessM = 0.20,
        double heightM = 3.00,
        const std::string& materialName = "Concrete");

    /// Adds a parametric curtain wall with vertical mullions, horizontal transoms, and glazing panels.
    [[nodiscard]] static Result<CurtainWallResult> AddCurtainWallGrid(
        IfcDocument& doc,
        const std::string& groupPrefix,
        const std::string& levelGlobalId,
        const Vec3& startXY,
        const Vec3& endXY,
        double heightM,
        int baysX = 4,
        int baysZ = 2,
        double mullionWidthM = 0.08,
        double mullionDepthM = 0.16);
};

} // namespace spark3d::bim
