#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <string>

namespace spark3d::bim {

struct RebarCageResult {
    RenderMeshNode mesh;
    std::size_t longitudinalBarCount = 0;
    std::size_t stirrupCount = 0;
    double totalLengthM = 0.0;
    double estimatedWeightKg = 0.0;
};

struct BoltedConnectionResult {
    RenderMeshNode mesh;
    std::size_t boltCount = 0;
    double estimatedShearCapacityKn = 0.0;
};

/// Pure C++20 3D structural detailing generator (zero Qt).
/// Produces parametric rebar cages (longitudinal bars + stirrups) and bolted steel gusset connections.
class StructuralDetailer {
public:
    /// Generates a 3D column rebar cage inside `columnBounds` with concrete cover.
    [[nodiscard]] static RebarCageResult BuildColumnRebarCage(
        const std::string& globalId,
        const Aabb3& columnBounds,
        double barDiaMm = 20.0,
        double stirrupDiaMm = 10.0,
        double coverMm = 40.0,
        double stirrupSpacingMm = 200.0);

    /// Generates a 3D steel gusset plate + bolt array connection centered at `center`.
    [[nodiscard]] static BoltedConnectionResult BuildBoltedGussetConnection(
        const std::string& globalId,
        const Vec3& center,
        double plateWidthM = 0.40,
        double plateHeightM = 0.40,
        double plateThickM = 0.016,
        int boltRows = 2,
        int boltCols = 2,
        double boltDiaMm = 20.0);
};

} // namespace spark3d::bim
