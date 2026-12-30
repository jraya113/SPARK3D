#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/element_shape.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <map>
#include <sstream>

namespace spark3d::bim {

namespace {

std::string LowerStr(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

std::pair<double, double> DensityAndCarbonFactor(const std::string& matName) {
    const std::string m = LowerStr(matName);
    if (m.find("steel") != std::string::npos)    return {7850.0, 1.55};  // kg/m3, kgCO2e/kg
    if (m.find("concrete") != std::string::npos) return {2400.0, 0.13};
    if (m.find("cmu") != std::string::npos)      return {1900.0, 0.18};
    if (m.find("brick") != std::string::npos)    return {1800.0, 0.24};
    if (m.find("aluminum") != std::string::npos) return {2700.0, 6.67};
    if (m.find("copper") != std::string::npos)   return {8960.0, 3.81};
    if (m.find("glass") != std::string::npos || m.find("glazing") != std::string::npos)
                                                 return {2500.0, 1.44};
    if (m.find("wood") != std::string::npos)     return {600.0,  0.46};
    if (m.find("air") != std::string::npos)      return {0.0,    0.0};
    return {1000.0, 0.50};
}

} // namespace

Vec3 BimConstraints::SnapPointToGrid(
    const IfcDocument& doc,
    const Vec3& point,
    double toleranceM) {
    Vec3 out = point;
    double bestDx = toleranceM;
    double bestDy = toleranceM;
    for (const auto& g : doc.GridLines()) {
        if (std::abs(g.end.x - g.start.x) < 1e-4) {
            const double d = std::abs(point.x - g.start.x);
            if (d <= bestDx) { bestDx = d; out.x = g.start.x; }
        } else if (std::abs(g.end.y - g.start.y) < 1e-4) {
            const double d = std::abs(point.y - g.start.y);
            if (d <= bestDy) { bestDy = d; out.y = g.start.y; }
        }
    }
    return out;
}

int BimConstraints::AdjustLevelElevation(
    IfcDocument& doc,
    std::string_view levelGlobalId,
    double newElevationM) {
    const auto oldLvl = doc.FindLevel(levelGlobalId);
    if (!oldLvl) return 0;
    const double delta = newElevationM - oldLvl->elevationMeters;
    if (std::abs(delta) < 1e-9) return 0;

    IfcLevel updatedLvl = *oldLvl;
    updatedLvl.elevationMeters = newElevationM;
    doc.UpdateLevel(updatedLvl);

    int count = 0;
    const std::vector<IfcElement> snapshot = doc.Elements();
    for (auto el : snapshot) {
        if (el.levelGlobalId == levelGlobalId) {
            el.bounds.min.z += delta;
            el.bounds.max.z += delta;
            doc.UpdateElement(el);
            ++count;
        } else if (auto it = el.properties.find("TopLevel");
                   it != el.properties.end() && it->second == levelGlobalId) {
            el.bounds.max.z += delta;
            doc.UpdateElement(el);
            ++count;
        }
    }
    return count;
}

bool BimConstraints::AlignElements(
    IfcDocument& doc,
    std::string_view movingGlobalId,
    std::string_view targetGlobalId,
    AlignFace face) {
    const auto mov = doc.FindElement(movingGlobalId);
    const auto tgt = doc.FindElement(targetGlobalId);
    if (!mov || !tgt) return false;

    IfcElement out = *mov;
    double dx = 0.0, dy = 0.0, dz = 0.0;
    switch (face) {
    case AlignFace::MinX:    dx = tgt->bounds.min.x - mov->bounds.min.x; break;
    case AlignFace::MaxX:    dx = tgt->bounds.max.x - mov->bounds.max.x; break;
    case AlignFace::MinY:    dy = tgt->bounds.min.y - mov->bounds.min.y; break;
    case AlignFace::MaxY:    dy = tgt->bounds.max.y - mov->bounds.max.y; break;
    case AlignFace::MinZ:    dz = tgt->bounds.min.z - mov->bounds.min.z; break;
    case AlignFace::MaxZ:    dz = tgt->bounds.max.z - mov->bounds.max.z; break;
    case AlignFace::CenterX: dx = tgt->bounds.Center().x - mov->bounds.Center().x; break;
    case AlignFace::CenterY: dy = tgt->bounds.Center().y - mov->bounds.Center().y; break;
    }
    out.bounds.min.x += dx; out.bounds.max.x += dx;
    out.bounds.min.y += dy; out.bounds.max.y += dy;
    out.bounds.min.z += dz; out.bounds.max.z += dz;
    return doc.UpdateElement(out);
}

std::vector<std::string> BimConstraints::CopyArrayLinear(
    IfcDocument& doc,
    std::string_view sourceGlobalId,
    int copyCount,
    double dx,
    double dy,
    double dz) {
    std::vector<std::string> created;
    if (copyCount <= 0) return created;
    const auto src = doc.FindElement(sourceGlobalId);
    if (!src) return created;

    for (int i = 1; i <= copyCount; ++i) {
        IfcElement copy = *src;
        copy.globalId = src->globalId + "_ARR_" + std::to_string(i);
        copy.name = src->name + " (Copy " + std::to_string(i) + ")";
        copy.bounds.min.x += dx * i; copy.bounds.max.x += dx * i;
        copy.bounds.min.y += dy * i; copy.bounds.max.y += dy * i;
        copy.bounds.min.z += dz * i; copy.bounds.max.z += dz * i;
        doc.AddElement(copy);
        created.push_back(copy.globalId);
    }
    return created;
}

std::string BimConstraints::MirrorElement(
    IfcDocument& doc,
    std::string_view sourceGlobalId,
    char axis,
    double planeCoord) {
    const auto src = doc.FindElement(sourceGlobalId);
    if (!src) return {};
    IfcElement m = *src;
    m.globalId = src->globalId + "_MIR";
    m.name = src->name + " (Mirrored)";
    if (axis == 'x' || axis == 'X') {
        const double x0 = 2.0 * planeCoord - src->bounds.max.x;
        const double x1 = 2.0 * planeCoord - src->bounds.min.x;
        m.bounds.min.x = std::min(x0, x1);
        m.bounds.max.x = std::max(x0, x1);
        MirrorShape(m, false);
    } else if (axis == 'y' || axis == 'Y') {
        const double y0 = 2.0 * planeCoord - src->bounds.max.y;
        const double y1 = 2.0 * planeCoord - src->bounds.min.y;
        m.bounds.min.y = std::min(y0, y1);
        m.bounds.max.y = std::max(y0, y1);
        MirrorShape(m, true);
    } else {
        return {};
    }
    doc.AddElement(m);
    return m.globalId;
}

std::vector<MaterialCarbonRow> BimConstraints::ComputeMaterialCarbonTakeoff(const IfcDocument& doc) {
    std::map<std::string, MaterialCarbonRow> agg;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        const std::string mat = el.materialName.empty() ? "Unspecified" : el.materialName;
        auto& row = agg[mat];
        row.materialName = mat;
        const double vol = SolidVolume(el);
        const auto [density, ef] = DensityAndCarbonFactor(mat);
        row.volumeM3 += vol;
        row.estimatedMassKg += vol * density;
        row.embodiedCarbonKgCO2e += vol * density * ef;
    }
    std::vector<MaterialCarbonRow> out;
    out.reserve(agg.size());
    for (auto& [k, r] : agg) {
        (void)k;
        out.push_back(std::move(r));
    }
    return out;
}

std::string BimConstraints::ExportMaterialCarbonCsv(const IfcDocument& doc) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    out << "Material,Volume_m3,Mass_kg,EmbodiedCarbon_kgCO2e\n";
    for (const auto& r : ComputeMaterialCarbonTakeoff(doc)) {
        out << "\"" << r.materialName << "\","
            << r.volumeM3 << ","
            << r.estimatedMassKg << ","
            << r.embodiedCarbonKgCO2e << "\n";
    }
    return out.str();
}

} // namespace spark3d::bim
