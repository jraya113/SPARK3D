#include "spark3d/bim/structural_detailing.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::bim {

namespace {

constexpr double kSteelDensityKgM3 = 7850.0;

void AppendBox(RenderMeshNode& node, const Vec3& mn, const Vec3& mx) {
    const auto base = static_cast<std::uint32_t>(node.vertices.size());
    const Vec3 p[8] = {
        {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z},
        {mn.x, mn.y, mx.z}, {mx.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z},
    };
    const int faces[6][4] = {
        {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6},
        {3, 0, 4, 7}, {4, 5, 6, 7}, {3, 2, 1, 0},
    };
    const Vec3 norms[6] = {
        {0, -1, 0}, {1, 0, 0}, {0, 1, 0},
        {-1, 0, 0}, {0, 0, 1}, {0, 0, -1},
    };
    for (int f = 0; f < 6; ++f) {
        const auto fb = static_cast<std::uint32_t>(base + f * 4);
        for (int k = 0; k < 4; ++k) {
            node.vertices.push_back({p[faces[f][k]], norms[f]});
        }
        node.indices.push_back(fb + 0);
        node.indices.push_back(fb + 1);
        node.indices.push_back(fb + 2);
        node.indices.push_back(fb + 0);
        node.indices.push_back(fb + 2);
        node.indices.push_back(fb + 3);
    }
}

} // namespace

RebarCageResult StructuralDetailer::BuildColumnRebarCage(
    const std::string& globalId,
    const Aabb3& columnBounds,
    double barDiaMm,
    double stirrupDiaMm,
    double coverMm,
    double stirrupSpacingMm) {
    RebarCageResult res;
    res.mesh.globalId = globalId;
    res.mesh.name = "Column Rebar Cage";
    res.mesh.type = IfcElementType::Column;
    res.mesh.discipline = IfcDiscipline::Structure;
    res.mesh.color = {0.42f, 0.24f, 0.16f, 1.0f}; // Oxidized rebar bronze

    const double cover = std::max(0.015, coverMm * 0.001);
    const double rBar = std::max(0.004, barDiaMm * 0.0005);
    const double rTie = std::max(0.003, stirrupDiaMm * 0.0005);
    const double spacing = std::max(0.075, stirrupSpacingMm * 0.001);

    const double x0 = columnBounds.min.x + cover;
    const double x1 = std::max(x0 + 0.05, columnBounds.max.x - cover);
    const double y0 = columnBounds.min.y + cover;
    const double y1 = std::max(y0 + 0.05, columnBounds.max.y - cover);
    const double z0 = columnBounds.min.z + cover;
    const double z1 = std::max(z0 + 0.10, columnBounds.max.z - cover);

    // 4 corner longitudinal bars
    const Vec3 corners[4] = {{x0, y0, 0}, {x1, y0, 0}, {x1, y1, 0}, {x0, y1, 0}};
    const double barLen = z1 - z0;
    for (const auto& c : corners) {
        AppendBox(res.mesh, {c.x - rBar, c.y - rBar, z0}, {c.x + rBar, c.y + rBar, z1});
        ++res.longitudinalBarCount;
        res.totalLengthM += barLen;
    }

    // Horizontal rectangular stirrup ties
    const double tiePerim = 2.0 * ((x1 - x0) + (y1 - y0));
    for (double z = z0; z <= z1 + 1e-6; z += spacing) {
        AppendBox(res.mesh, {x0 - rTie, y0 - rTie, z - rTie}, {x1 + rTie, y0 + rTie, z + rTie});
        AppendBox(res.mesh, {x0 - rTie, y1 - rTie, z - rTie}, {x1 + rTie, y1 + rTie, z + rTie});
        AppendBox(res.mesh, {x0 - rTie, y0 - rTie, z - rTie}, {x0 + rTie, y1 + rTie, z + rTie});
        AppendBox(res.mesh, {x1 - rTie, y0 - rTie, z - rTie}, {x1 + rTie, y1 + rTie, z + rTie});
        ++res.stirrupCount;
        res.totalLengthM += tiePerim;
    }

    const double barArea = std::numbers::pi * rBar * rBar;
    const double tieArea = std::numbers::pi * rTie * rTie;
    const double vol = static_cast<double>(res.longitudinalBarCount) * barLen * barArea +
                       static_cast<double>(res.stirrupCount) * tiePerim * tieArea;
    res.estimatedWeightKg = vol * kSteelDensityKgM3;
    return res;
}

BoltedConnectionResult StructuralDetailer::BuildBoltedGussetConnection(
    const std::string& globalId,
    const Vec3& center,
    double plateWidthM,
    double plateHeightM,
    double plateThickM,
    int boltRows,
    int boltCols,
    double boltDiaMm) {
    BoltedConnectionResult res;
    res.mesh.globalId = globalId;
    res.mesh.name = "Bolted Gusset Connection";
    res.mesh.type = IfcElementType::Generic;
    res.mesh.discipline = IfcDiscipline::Structure;
    res.mesh.color = {0.48f, 0.54f, 0.62f, 1.0f};

    const double hw = std::max(0.05, plateWidthM * 0.5);
    const double hh = std::max(0.05, plateHeightM * 0.5);
    const double ht = std::max(0.004, plateThickM * 0.5);
    AppendBox(res.mesh,
              {center.x - hw, center.y - ht, center.z - hh},
              {center.x + hw, center.y + ht, center.z + hh});

    const int rows = std::max(1, boltRows);
    const int cols = std::max(1, boltCols);
    const double rBolt = std::max(0.006, boltDiaMm * 0.0005);
    const double headDepth = ht + 0.014;

    for (int r = 0; r < rows; ++r) {
        const double tz = (rows == 1) ? 0.5 : static_cast<double>(r) / static_cast<double>(rows - 1);
        const double bz = center.z + (-hh * 0.55) + (hh * 1.10) * tz;
        for (int c = 0; c < cols; ++c) {
            const double tx = (cols == 1) ? 0.5 : static_cast<double>(c) / static_cast<double>(cols - 1);
            const double bx = center.x + (-hw * 0.55) + (hw * 1.10) * tx;
            AppendBox(res.mesh,
                      {bx - rBolt, center.y - headDepth, bz - rBolt},
                      {bx + rBolt, center.y + headDepth, bz + rBolt});
            ++res.boltCount;
        }
    }

    // Approximate A325-N single-shear nominal capacity (~0.48 * Fub * Ab per bolt)
    const double boltAreaM2 = std::numbers::pi * rBolt * rBolt;
    const double fubKpa = 825000.0; // 825 MPa tensile strength
    res.estimatedShearCapacityKn = static_cast<double>(res.boltCount) * 0.48 * fubKpa * boltAreaM2 * 0.75;
    return res;
}

} // namespace spark3d::bim
