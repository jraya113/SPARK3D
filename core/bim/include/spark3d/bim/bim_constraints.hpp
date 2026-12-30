#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::bim {

enum class AlignFace {
    MinX,
    MaxX,
    MinY,
    MaxY,
    MinZ,
    MaxZ,
    CenterX,
    CenterY,
};

struct MaterialCarbonRow {
    std::string materialName;
    double volumeM3 = 0.0;
    double estimatedMassKg = 0.0;
    double embodiedCarbonKgCO2e = 0.0;
};

/// Pure headless C++20 Revit-style Parametric Constraints & Modify Tools (zero Qt).
/// Implements Level-elevation cascading, Grid snapping, Align (AL), Linear Array (AR),
/// Mirror (MM), and Embodied Carbon Material Takeoff.
class BimConstraints {
public:
    /// Snaps an XY point to the nearest structural grid line within `toleranceM`.
    [[nodiscard]] static Vec3 SnapPointToGrid(
        const IfcDocument& doc,
        const Vec3& point,
        double toleranceM = 0.35);

    /// Moves a level to `newElevationM` and cascades vertical shifts to hosted elements
    /// while stretching multi-story columns/stairs anchored to that level.
    /// Returns the number of elements updated.
    static int AdjustLevelElevation(
        IfcDocument& doc,
        std::string_view levelGlobalId,
        double newElevationM);

    /// Revit `AL` (Align) command: shifts `movingGlobalId` to align one face/center
    /// with `targetGlobalId`.
    static bool AlignElements(
        IfcDocument& doc,
        std::string_view movingGlobalId,
        std::string_view targetGlobalId,
        AlignFace face);

    /// Revit `AR` (Linear Array) command: creates `copyCount` evenly spaced duplicates
    /// offset by `(dx, dy, dz)` per step. Returns newly created GlobalIds.
    static std::vector<std::string> CopyArrayLinear(
        IfcDocument& doc,
        std::string_view sourceGlobalId,
        int copyCount,
        double dx,
        double dy,
        double dz);

    /// Revit `MM` (Mirror) command: creates a mirrored duplicate across plane `axis = planeCoord`
    /// where `axis` is 'X' or 'Y'. Returns new GlobalId or empty string on failure.
    static std::string MirrorElement(
        IfcDocument& doc,
        std::string_view sourceGlobalId,
        char axis,
        double planeCoord);

    /// Computes Material Takeoff with approximate density (kg/m3) and embodied carbon (kgCO2e).
    [[nodiscard]] static std::vector<MaterialCarbonRow> ComputeMaterialCarbonTakeoff(
        const IfcDocument& doc);

    [[nodiscard]] static std::string ExportMaterialCarbonCsv(const IfcDocument& doc);
};

} // namespace spark3d::bim
