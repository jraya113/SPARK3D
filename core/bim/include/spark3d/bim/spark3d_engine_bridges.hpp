#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::bim {

// ---------------------------------------------------------------------------
// What the BIM core asks of SPARK3D's other engines
// (It does not depend on them itself.)
// ---------------------------------------------------------------------------

/// Priority 2: CAD Interop & Rich PDF (`libdxfrw` DWG/DXF + `libharu` PDF).
class ICadInteropBridge {
public:
    virtual ~ICadInteropBridge() = default;
    [[nodiscard]] virtual Result<std::size_t> ImportDwgOrDxf(
        IfcDocument& targetDoc,
        const std::filesystem::path& cadPath) = 0;
    [[nodiscard]] virtual Result<bool> ExportRichPdf(
        const IfcDocument& doc,
        const std::vector<std::string>& sheetNos,
        const std::filesystem::path& outputPdfPath) = 0;
};

/// Priority 3: B-Rep Solids & 2D Constraint Sketcher (`opencascade` + `libslvs`).
class IBrepSketchBridge {
public:
    virtual ~IBrepSketchBridge() = default;
    [[nodiscard]] virtual Result<RenderMeshNode> TessellateBrepWallWithOpening(
        const Vec3& startXY,
        const Vec3& endXY,
        double thicknessM,
        double heightM,
        double openingWidthM,
        double openingHeightM,
        double openingOffsetM) = 0;
    [[nodiscard]] virtual Result<bool> Solve2DSketchConstraints(
        std::vector<Vec3>& controlPoints,
        const std::vector<std::string>& constraintExprs) = 0;
};

/// Priority 4: 3D FEA Meshing & Stress Solver (`gmsh` + `calculix`).
struct FeaSolveSummary {
    bool converged = false;
    std::size_t nodeCount = 0;
    std::size_t elementCount = 0;
    double maxDisplacementMm = 0.0;
    double maxVonMisesMpa = 0.0;
    std::string reportText;
};

class IFeaSolverBridge {
public:
    virtual ~IFeaSolverBridge() = default;
    [[nodiscard]] virtual Result<FeaSolveSummary> RunStatic3DAnalysis(
        const IfcDocument& doc,
        double lateralLoadKn,
        double gravityLoadKpa) = 0;
};

} // namespace spark3d::bim
