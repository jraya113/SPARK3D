#include "spark3d/bim/advanced_geometry.hpp"

#include "spark3d/bim/part_form.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <sstream>

namespace spark3d::bim {

namespace {

constexpr double kDegToRad = std::numbers::pi / 180.0;

void AppendQuad(
    RenderMeshNode& node,
    const Vec3& p0,
    const Vec3& p1,
    const Vec3& p2,
    const Vec3& p3,
    const Vec3& n) {
    const auto base = static_cast<std::uint32_t>(node.vertices.size());
    node.vertices.push_back({p0, n});
    node.vertices.push_back({p1, n});
    node.vertices.push_back({p2, n});
    node.vertices.push_back({p3, n});
    node.indices.push_back(base + 0);
    node.indices.push_back(base + 1);
    node.indices.push_back(base + 2);
    node.indices.push_back(base + 0);
    node.indices.push_back(base + 2);
    node.indices.push_back(base + 3);
}

} // namespace

RenderMeshNode AdvancedGeometryBuilder::BuildAngledWallMesh(
    const std::string& globalId,
    const std::string& name,
    const Vec3& startXY,
    const Vec3& endXY,
    double thicknessM,
    double heightM,
    double baseZ) {
    RenderMeshNode node;
    node.globalId = globalId;
    node.name = name;
    node.type = IfcElementType::Wall;
    node.discipline = IfcDiscipline::Architecture;
    node.color = {0.82f, 0.79f, 0.74f, 1.0f};

    const double dx = endXY.x - startXY.x;
    const double dy = endXY.y - startXY.y;
    const double len = std::max(1e-6, std::hypot(dx, dy));
    const double ux = dx / len;
    const double uy = dy / len;
    const double nx = -uy;
    const double ny = ux;
    const double halfT = std::max(0.01, thicknessM * 0.5);
    const double z0 = baseZ;
    const double z1 = baseZ + std::max(0.1, heightM);

    const Vec3 b0{startXY.x - nx * halfT, startXY.y - ny * halfT, z0};
    const Vec3 b1{endXY.x   - nx * halfT, endXY.y   - ny * halfT, z0};
    const Vec3 b2{endXY.x   + nx * halfT, endXY.y   + ny * halfT, z0};
    const Vec3 b3{startXY.x + nx * halfT, startXY.y + ny * halfT, z0};

    const Vec3 t0{b0.x, b0.y, z1};
    const Vec3 t1{b1.x, b1.y, z1};
    const Vec3 t2{b2.x, b2.y, z1};
    const Vec3 t3{b3.x, b3.y, z1};

    AppendQuad(node, b0, b1, t1, t0, {-nx, -ny, 0.0});
    AppendQuad(node, b2, b3, t3, t2, {nx, ny, 0.0});
    AppendQuad(node, b3, b0, t0, t3, {-ux, -uy, 0.0});
    AppendQuad(node, b1, b2, t2, t1, {ux, uy, 0.0});
    AppendQuad(node, t0, t1, t2, t3, {0.0, 0.0, 1.0});
    AppendQuad(node, b3, b2, b1, b0, {0.0, 0.0, -1.0});
    return node;
}

RenderMeshNode AdvancedGeometryBuilder::BuildCurvedWallMesh(
    const std::string& globalId,
    const std::string& name,
    const Vec3& centerXY,
    double radiusM,
    double startAngleDeg,
    double endAngleDeg,
    double thicknessM,
    double heightM,
    int segments,
    double baseZ) {
    RenderMeshNode node;
    node.globalId = globalId;
    node.name = name;
    node.type = IfcElementType::Wall;
    node.discipline = IfcDiscipline::Architecture;
    node.color = {0.80f, 0.78f, 0.74f, 1.0f};

    const int segs = std::max(3, segments);
    const double halfT = std::max(0.01, thicknessM * 0.5);
    const double rIn = std::max(0.1, radiusM - halfT);
    const double rOut = rIn + std::max(0.02, thicknessM);
    const double z0 = baseZ;
    const double z1 = baseZ + std::max(0.1, heightM);
    const double a0 = startAngleDeg * kDegToRad;
    const double a1 = endAngleDeg * kDegToRad;

    for (int i = 0; i < segs; ++i) {
        const double t0 = static_cast<double>(i) / static_cast<double>(segs);
        const double t1 = static_cast<double>(i + 1) / static_cast<double>(segs);
        const double ang0 = a0 + (a1 - a0) * t0;
        const double ang1 = a0 + (a1 - a0) * t1;
        const double c0 = std::cos(ang0), s0 = std::sin(ang0);
        const double c1 = std::cos(ang1), s1 = std::sin(ang1);
        const double cm = std::cos(0.5 * (ang0 + ang1));
        const double sm = std::sin(0.5 * (ang0 + ang1));

        const Vec3 ib0{centerXY.x + rIn * c0,  centerXY.y + rIn * s0,  z0};
        const Vec3 ib1{centerXY.x + rIn * c1,  centerXY.y + rIn * s1,  z0};
        const Vec3 ob0{centerXY.x + rOut * c0, centerXY.y + rOut * s0, z0};
        const Vec3 ob1{centerXY.x + rOut * c1, centerXY.y + rOut * s1, z0};
        const Vec3 it0{ib0.x, ib0.y, z1}, it1{ib1.x, ib1.y, z1};
        const Vec3 ot0{ob0.x, ob0.y, z1}, ot1{ob1.x, ob1.y, z1};

        AppendQuad(node, ob0, ob1, ot1, ot0, {cm, sm, 0.0});
        AppendQuad(node, ib1, ib0, it0, it1, {-cm, -sm, 0.0});
        AppendQuad(node, it0, ot0, ot1, it1, {0.0, 0.0, 1.0});
        AppendQuad(node, ob0, ib0, ib1, ob1, {0.0, 0.0, -1.0});

        if (i == 0) {
            AppendQuad(node, ib0, ob0, ot0, it0, {s0, -c0, 0.0});
        }
        if (i == segs - 1) {
            AppendQuad(node, ob1, ib1, it1, ot1, {-s1, c1, 0.0});
        }
    }
    return node;
}

Result<std::string> AdvancedGeometryBuilder::AddAngledWall(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& name,
    const std::string& levelGlobalId,
    const Vec3& startXY,
    const Vec3& endXY,
    double thicknessM,
    double heightM,
    const std::string& materialName) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) {
        return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    }
    const double len = std::hypot(endXY.x - startXY.x, endXY.y - startXY.y);
    if (len < 0.05) {
        return Result<std::string>::Failure("Angled wall length must be at least 0.05 m.");
    }
    const double angleDeg = std::atan2(endXY.y - startXY.y, endXY.x - startXY.x) * (180.0 / std::numbers::pi);

    IfcElement el;
    el.globalId = globalId;
    el.name = name;
    el.type = IfcElementType::Wall;
    el.discipline = IfcDiscipline::Architecture;
    el.levelGlobalId = levelGlobalId;
    el.materialName = materialName;
    el.properties["AngleDeg"] = NumberText(angleDeg);
    el.properties["LengthM"] = NumberText(len);
    el.properties["ThicknessM"] = NumberText(thicknessM);
    el.properties["HeightM"] = NumberText(heightM);
    el.properties["StartX"] = NumberText(startXY.x);
    el.properties["StartY"] = NumberText(startXY.y);
    el.properties["EndX"] = NumberText(endXY.x);
    el.properties["EndY"] = NumberText(endXY.y);
    const double z = lvl->elevationMeters;
    SetForm(el, RunForm({startXY.x, startXY.y, z}, {endXY.x, endXY.y, z}, std::max(0.02, thicknessM), heightM));
    doc.AddElement(el);
    return Result<std::string>::Success(globalId);
}

namespace {

/// The bars of a curtain wall
void AddMullions(int nx, const Vec3& startXY, double dx, double dy, const std::string& groupPrefix,
                 const std::string& levelGlobalId, bool alongX, double mw, double md, double z0, double heightM, IfcDocument& doc,
                 CurtainWallResult& res, int nz, const Vec3& endXY) {
    // Vertical mullions
    for (int i = 0; i <= nx; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(nx);
        const double cx = startXY.x + dx * t;
        const double cy = startXY.y + dy * t;
        IfcElement m;
        m.globalId = groupPrefix + "_MUL_" + std::to_string(i + 1);
        m.name = "Curtain Mullion " + std::to_string(i + 1);
        m.type = IfcElementType::Column;
        m.discipline = IfcDiscipline::Architecture;
        m.levelGlobalId = levelGlobalId;
        m.materialName = "Anodized Aluminum";
        m.bounds = alongX
            ? Aabb3{{cx - mw * 0.5, cy - md * 0.5, z0}, {cx + mw * 0.5, cy + md * 0.5, z0 + heightM}}
            : Aabb3{{cx - md * 0.5, cy - mw * 0.5, z0}, {cx + md * 0.5, cy + mw * 0.5, z0 + heightM}};
        doc.AddElement(m);
        res.createdElementIds.push_back(m.globalId);
        ++res.mullionCount;
    }

    // Horizontal transoms
    for (int j = 0; j <= nz; ++j) {
        const double cz = z0 + heightM * (static_cast<double>(j) / static_cast<double>(nz));
        IfcElement tr;
        tr.globalId = groupPrefix + "_TRN_" + std::to_string(j + 1);
        tr.name = "Curtain Transom " + std::to_string(j + 1);
        tr.type = IfcElementType::Beam;
        tr.discipline = IfcDiscipline::Architecture;
        tr.levelGlobalId = levelGlobalId;
        tr.materialName = "Anodized Aluminum";
        tr.bounds = alongX
            ? Aabb3{{std::min(startXY.x, endXY.x), startXY.y - md * 0.5, cz - mw * 0.5},
                    {std::max(startXY.x, endXY.x), startXY.y + md * 0.5, cz + mw * 0.5}}
            : Aabb3{{startXY.x - md * 0.5, std::min(startXY.y, endXY.y), cz - mw * 0.5},
                    {startXY.x + md * 0.5, std::max(startXY.y, endXY.y), cz + mw * 0.5}};
        doc.AddElement(tr);
        res.createdElementIds.push_back(tr.globalId);
        ++res.transomCount;
    }
}

/// The glass between the bars
void AddPanels(int nx, int nz, double z0, double heightM, double mw, const std::string& groupPrefix,
               const std::string& levelGlobalId, const Vec3& startXY, double dx, double dy, bool alongX, IfcDocument& doc,
               CurtainWallResult& res) {
    // Glazing panels
    for (int i = 0; i < nx; ++i) {
        const double t0 = static_cast<double>(i) / static_cast<double>(nx);
        const double t1 = static_cast<double>(i + 1) / static_cast<double>(nx);
        for (int j = 0; j < nz; ++j) {
            const double pz0 = z0 + heightM * (static_cast<double>(j) / static_cast<double>(nz)) + mw * 0.5;
            const double pz1 = z0 + heightM * (static_cast<double>(j + 1) / static_cast<double>(nz)) - mw * 0.5;
            IfcElement gl;
            gl.globalId = groupPrefix + "_GLZ_" + std::to_string(i + 1) + "_" + std::to_string(j + 1);
            gl.name = "Curtain Glazing " + std::to_string(i + 1) + "-" + std::to_string(j + 1);
            gl.type = IfcElementType::Window;
            gl.discipline = IfcDiscipline::Architecture;
            gl.levelGlobalId = levelGlobalId;
            gl.materialName = "Low-E Tempered Glass";
            const double x0 = startXY.x + dx * t0;
            const double x1 = startXY.x + dx * t1;
            const double y0 = startXY.y + dy * t0;
            const double y1 = startXY.y + dy * t1;
            gl.bounds = alongX
                ? Aabb3{{std::min(x0, x1) + mw * 0.5, startXY.y - 0.015, pz0},
                        {std::max(x0, x1) - mw * 0.5, startXY.y + 0.015, pz1}}
                : Aabb3{{startXY.x - 0.015, std::min(y0, y1) + mw * 0.5, pz0},
                        {startXY.x + 0.015, std::max(y0, y1) - mw * 0.5, pz1}};
            doc.AddElement(gl);
            res.createdElementIds.push_back(gl.globalId);
            ++res.glazingPanelCount;
        }
    }
}

} // namespace

Result<CurtainWallResult> AdvancedGeometryBuilder::AddCurtainWallGrid(
    IfcDocument& doc,
    const std::string& groupPrefix,
    const std::string& levelGlobalId,
    const Vec3& startXY,
    const Vec3& endXY,
    double heightM,
    int baysX,
    int baysZ,
    double mullionWidthM,
    double mullionDepthM) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) {
        return Result<CurtainWallResult>::Failure("Level not found: " + levelGlobalId);
    }
    const int nx = std::max(1, baysX);
    const int nz = std::max(1, baysZ);
    const double dx = endXY.x - startXY.x;
    const double dy = endXY.y - startXY.y;
    const double span = std::hypot(dx, dy);
    if (span < 0.2 || heightM < 0.5) {
        return Result<CurtainWallResult>::Failure("Curtain wall span and height must be positive.");
    }

    CurtainWallResult res;
    res.groupId = groupPrefix;
    const bool alongX = std::abs(dx) >= std::abs(dy);
    const double z0 = lvl->elevationMeters;
    const double mw = std::max(0.03, mullionWidthM);
    const double md = std::max(0.05, mullionDepthM);

    AddMullions(nx, startXY, dx, dy, groupPrefix, levelGlobalId, alongX, mw, md, z0, heightM, doc, res, nz, endXY);

    AddPanels(nx, nz, z0, heightM, mw, groupPrefix, levelGlobalId, startXY, dx, dy, alongX, doc, res);

    return Result<CurtainWallResult>::Success(std::move(res));
}

} // namespace spark3d::bim
