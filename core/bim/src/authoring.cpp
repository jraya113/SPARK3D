#include "spark3d/bim/authoring.hpp"

#include "default_types.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace spark3d::bim {

namespace {

/// Gives a wall or a beam that is not along X or Y the shape of a box around its line. Its bounds had only
/// the longer of the two directions before.
void SlantAlong(IfcElement& element, const Vec3& start, const Vec3& end, double width) {
    const double dx = end.x - start.x;
    const double dy = end.y - start.y;
    if (std::min(std::abs(dx), std::abs(dy)) < 1e-6) {
        return;
    }
    const double half = width * 0.5 / std::hypot(dx, dy);
    const double low = element.bounds.min.z;
    const double high = element.bounds.max.z;
    ElementMesh mesh;
    for (const double z : {low, high}) {
        mesh.points.push_back({start.x + dy * half, start.y - dx * half, z});
        mesh.points.push_back({end.x + dy * half, end.y - dx * half, z});
        mesh.points.push_back({end.x - dy * half, end.y + dx * half, z});
        mesh.points.push_back({start.x - dy * half, start.y + dx * half, z});
    }
    mesh.triangles = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}};
    for (std::uint32_t i = 0; i < 4; ++i) {
        const std::uint32_t next = (i + 1) % 4;
        mesh.triangles.push_back({i, next, next + 4});
        mesh.triangles.push_back({i, next + 4, i + 4});
    }
    SetShape(element, std::move(mesh));
}

} // namespace

Result<std::string> BimAuthoring::AddWallBetween(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& name,
    const std::string& levelGlobalId,
    const Vec3& startXY,
    const Vec3& endXY,
    double thicknessM,
    double heightM,
    const std::string& material) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) {
        return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    }
    if (thicknessM <= 0.01 || heightM <= 0.1) {
        return Result<std::string>::Failure("Wall thickness and height must be positive.");
    }
    const double dx = std::abs(endXY.x - startXY.x);
    const double dy = std::abs(endXY.y - startXY.y);
    if (dx < 0.05 && dy < 0.05) {
        return Result<std::string>::Failure("Wall length must be at least 0.05 m.");
    }

    Aabb3 bb;
    if (dx >= dy) {
        const double yMid = (startXY.y + endXY.y) * 0.5;
        bb.min = {std::min(startXY.x, endXY.x), yMid - thicknessM * 0.5, lvl->elevationMeters};
        bb.max = {std::max(startXY.x, endXY.x), yMid + thicknessM * 0.5, lvl->elevationMeters + heightM};
    } else {
        const double xMid = (startXY.x + endXY.x) * 0.5;
        bb.min = {xMid - thicknessM * 0.5, std::min(startXY.y, endXY.y), lvl->elevationMeters};
        bb.max = {xMid + thicknessM * 0.5, std::max(startXY.y, endXY.y), lvl->elevationMeters + heightM};
    }

    IfcElement wall{globalId, name, IfcElementType::Wall, IfcDiscipline::Architecture,
                    levelGlobalId, "", material, TypeFor(doc, IfcElementType::Wall, material, thicknessM, heightM), BimPhase::NewConstruction, bb, {}};
    SlantAlong(wall, startXY, endXY, thicknessM);
    doc.AddElement(wall);
    return Result<std::string>::Success(globalId);
}

Result<std::string> BimAuthoring::AddHostedOpening(
    IfcDocument& doc,
    const std::string& hostWallGlobalId,
    const std::string& globalId,
    const std::string& name,
    IfcElementType type,
    double offsetAlongWallM,
    double sillHeightM,
    double widthM,
    double heightM,
    const std::string& material) {
    if (type != IfcElementType::Door && type != IfcElementType::Window) {
        return Result<std::string>::Failure("Hosted opening must be Door or Window.");
    }
    const auto wall = doc.FindElement(hostWallGlobalId);
    if (!wall || wall->type != IfcElementType::Wall) {
        return Result<std::string>::Failure("Host wall not found: " + hostWallGlobalId);
    }
    if (!IsPlainBox(*wall)) {
        return Result<std::string>::Failure("Doors and windows need a straight wall along X or Y.");
    }
    if (widthM <= 0.05 || heightM <= 0.05 || offsetAlongWallM < 0.0 || sillHeightM < 0.0) {
        return Result<std::string>::Failure("Invalid opening dimensions or offset.");
    }

    const bool alongX = wall->bounds.SizeX() >= wall->bounds.SizeY();
    const double wallLen = alongX ? wall->bounds.SizeX() : wall->bounds.SizeY();
    const double wallH = wall->bounds.SizeZ();
    if (offsetAlongWallM + widthM > wallLen + 1e-6) {
        return Result<std::string>::Failure("Opening exceeds host wall length.");
    }
    if (sillHeightM + heightM > wallH + 1e-6) {
        return Result<std::string>::Failure("Opening exceeds host wall height.");
    }

    Aabb3 bb = wall->bounds;
    bb.min.z = wall->bounds.min.z + sillHeightM;
    bb.max.z = bb.min.z + heightM;
    if (alongX) {
        bb.min.x = wall->bounds.min.x + offsetAlongWallM;
        bb.max.x = bb.min.x + widthM;
    } else {
        bb.min.y = wall->bounds.min.y + offsetAlongWallM;
        bb.max.y = bb.min.y + widthM;
    }

    doc.AddElement({globalId, name, type, IfcDiscipline::Architecture,
                    wall->levelGlobalId, hostWallGlobalId, material,
                    TypeFor(doc, type, material, widthM, heightM),
                    BimPhase::NewConstruction, bb, {}});
    return Result<std::string>::Success(globalId);
}

Result<std::string> BimAuthoring::AddSlab(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& name,
    const std::string& levelGlobalId,
    double minX,
    double minY,
    double maxX,
    double maxY,
    double thicknessM,
    const std::string& material) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    if (maxX <= minX || maxY <= minY || thicknessM <= 0.01) {
        return Result<std::string>::Failure("Invalid slab dimensions.");
    }
    Aabb3 bb{{minX, minY, lvl->elevationMeters - thicknessM},
             {maxX, maxY, lvl->elevationMeters}};
    doc.AddElement({globalId, name, IfcElementType::Slab, IfcDiscipline::Structure,
                    levelGlobalId, "", material, TypeFor(doc, IfcElementType::Slab, material, thicknessM, thicknessM), BimPhase::NewConstruction, bb, {}});
    return Result<std::string>::Success(globalId);
}

Result<std::string> BimAuthoring::AddStructuralColumn(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& name,
    const std::string& baseLevelGlobalId,
    const std::string& topLevelGlobalId,
    double x,
    double y,
    double sectionSizeM,
    const std::string& material) {
    const auto baseLvl = doc.FindLevel(baseLevelGlobalId);
    const auto topLvl = doc.FindLevel(topLevelGlobalId);
    if (!baseLvl || !topLvl) {
        return Result<std::string>::Failure("Base or top level not found.");
    }
    if (topLvl->elevationMeters <= baseLvl->elevationMeters) {
        return Result<std::string>::Failure("Top level must be above base level.");
    }
    const double h = sectionSizeM * 0.5;
    Aabb3 bb{{x - h, y - h, baseLvl->elevationMeters},
             {x + h, y + h, topLvl->elevationMeters}};
    doc.AddElement({globalId, name, IfcElementType::Column, IfcDiscipline::Structure,
                    baseLevelGlobalId, "", material, TypeFor(doc, IfcElementType::Column, material, sectionSizeM, sectionSizeM), BimPhase::NewConstruction, bb, {}});
    return Result<std::string>::Success(globalId);
}

Result<std::string> BimAuthoring::AddStructuralBeam(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& name,
    const std::string& levelGlobalId,
    const Vec3& startXY,
    const Vec3& endXY,
    double widthM,
    double depthM,
    double topOffsetBelowLevelM,
    const std::string& material) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    const double zTop = lvl->elevationMeters - topOffsetBelowLevelM;
    const double zBot = zTop - depthM;
    const double dx = std::abs(endXY.x - startXY.x);
    const double dy = std::abs(endXY.y - startXY.y);
    Aabb3 bb;
    if (dx >= dy) {
        const double yMid = (startXY.y + endXY.y) * 0.5;
        bb.min = {std::min(startXY.x, endXY.x), yMid - widthM * 0.5, zBot};
        bb.max = {std::max(startXY.x, endXY.x), yMid + widthM * 0.5, zTop};
    } else {
        const double xMid = (startXY.x + endXY.x) * 0.5;
        bb.min = {xMid - widthM * 0.5, std::min(startXY.y, endXY.y), zBot};
        bb.max = {xMid + widthM * 0.5, std::max(startXY.y, endXY.y), zTop};
    }
    IfcElement beam{globalId, name, IfcElementType::Beam, IfcDiscipline::Structure,
                    levelGlobalId, "", material, TypeFor(doc, IfcElementType::Beam, material, widthM, depthM), BimPhase::NewConstruction, bb, {}};
    SlantAlong(beam, startXY, endXY, widthM);
    doc.AddElement(beam);
    return Result<std::string>::Success(globalId);
}

Result<std::vector<std::string>> BimAuthoring::AddMepRun(
    IfcDocument& doc,
    const std::string& idPrefix,
    const std::string& levelGlobalId,
    IfcElementType type,
    const std::vector<Vec3>& waypoints,
    double widthOrDiaM,
    double heightM,
    const std::string& material,
    const std::string& name) {
    if (type != IfcElementType::Duct && type != IfcElementType::Pipe) {
        return Result<std::vector<std::string>>::Failure("MEP run type must be Duct or Pipe.");
    }
    if (waypoints.size() < 2) {
        return Result<std::vector<std::string>>::Failure("MEP run requires at least 2 waypoints.");
    }
    if (!doc.FindLevel(levelGlobalId)) {
        return Result<std::vector<std::string>>::Failure("Level not found: " + levelGlobalId);
    }

    const double hw = widthOrDiaM * 0.5;
    const double hh = heightM * 0.5;
    std::vector<std::string> ids;
    for (std::size_t i = 0; i + 1 < waypoints.size(); ++i) {
        const auto& a = waypoints[i];
        const auto& b = waypoints[i + 1];
        Aabb3 bb{
            {std::min(a.x, b.x) - hw, std::min(a.y, b.y) - hw, std::min(a.z, b.z) - hh},
            {std::max(a.x, b.x) + hw, std::max(a.y, b.y) + hw, std::max(a.z, b.z) + hh},
        };
        const std::string segId = idPrefix + "_SEG_" + std::to_string(i + 1);
        const std::string segName = name.empty() ? NewPartName(doc, type)
                                    : waypoints.size() == 2 ? name
                                                            : name + ", part " + std::to_string(i + 1);
        doc.AddElement({segId, segName,
                        type, IfcDiscipline::MEP, levelGlobalId, "", material,
                        TypeFor(doc, type, material, widthOrDiaM, heightM),
                        BimPhase::NewConstruction, bb, {}});
        ids.push_back(segId);
    }
    return Result<std::vector<std::string>>::Success(std::move(ids));
}

Result<std::string> BimAuthoring::AddRoomSpace(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& name,
    const std::string& levelGlobalId,
    double minX,
    double minY,
    double maxX,
    double maxY,
    double heightM,
    int occupancy) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    Aabb3 bb{{minX, minY, lvl->elevationMeters},
             {maxX, maxY, lvl->elevationMeters + heightM}};
    doc.AddElement({globalId, name, IfcElementType::Space, IfcDiscipline::Architecture,
                    levelGlobalId, "", "Interior Air", "", BimPhase::NewConstruction, bb,
                    {{"Occupancy", std::to_string(occupancy)}}});
    return Result<std::string>::Success(globalId);
}

Result<std::string> BimAuthoring::AddStair(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& name,
    const std::string& baseLevelGlobalId,
    const std::string& topLevelGlobalId,
    double minX,
    double minY,
    double widthM,
    double runLengthM,
    int stepCount,
    const std::string& material) {
    const auto base = doc.FindLevel(baseLevelGlobalId);
    const auto top = doc.FindLevel(topLevelGlobalId);
    if (!base || !top) {
        return Result<std::string>::Failure("Stair base/top level not found.");
    }
    if (top->elevationMeters <= base->elevationMeters) {
        return Result<std::string>::Failure("Stair top level must be higher than base level.");
    }
    if (stepCount < 2 || widthM <= 0.0 || runLengthM <= 0.0) {
        return Result<std::string>::Failure("Invalid stair geometry parameters.");
    }
    Aabb3 bb{{minX, minY, base->elevationMeters},
             {minX + runLengthM, minY + widthM, top->elevationMeters}};
    doc.AddElement({globalId, name, IfcElementType::Stair, IfcDiscipline::Architecture,
                    baseLevelGlobalId, "", material, TypeFor(doc, IfcElementType::Stair, material, widthM, top->elevationMeters - base->elevationMeters), BimPhase::NewConstruction, bb,
                    {{"StepCount", std::to_string(stepCount)},
                     {"TopLevel", topLevelGlobalId}}});
    return Result<std::string>::Success(globalId);
}

Result<std::string> BimAuthoring::AddFooting(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& name,
    const std::string& levelGlobalId,
    double centerX,
    double centerY,
    double sizeX,
    double sizeY,
    double thicknessM,
    const std::string& material) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    if (sizeX <= 0.0 || sizeY <= 0.0 || thicknessM <= 0.0) {
        return Result<std::string>::Failure("Footing dimensions must be positive.");
    }
    Aabb3 bb{{centerX - sizeX * 0.5, centerY - sizeY * 0.5, lvl->elevationMeters - 0.25 - thicknessM},
             {centerX + sizeX * 0.5, centerY + sizeY * 0.5, lvl->elevationMeters - 0.25}};
    doc.AddElement({globalId, name, IfcElementType::Footing, IfcDiscipline::Structure,
                    levelGlobalId, "", material, TypeFor(doc, IfcElementType::Footing, material, sizeX, sizeY), BimPhase::NewConstruction, bb,
                    {{"BearingPSF", "3000"}}});
    return Result<std::string>::Success(globalId);
}

Result<std::string> BimAuthoring::AddRoof(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& name,
    const std::string& levelGlobalId,
    double minX,
    double minY,
    double maxX,
    double maxY,
    double thicknessM,
    const std::string& material) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    if (maxX <= minX || maxY <= minY || thicknessM <= 0.0) {
        return Result<std::string>::Failure("Roof dimensions must be positive.");
    }
    Aabb3 bb{{minX, minY, lvl->elevationMeters},
             {maxX, maxY, lvl->elevationMeters + thicknessM}};
    doc.AddElement({globalId, name, IfcElementType::Roof, IfcDiscipline::Architecture,
                    levelGlobalId, "", material, TypeFor(doc, IfcElementType::Roof, material, thicknessM, thicknessM), BimPhase::NewConstruction, bb,
                    {{"RValue", "R-30"}}});
    return Result<std::string>::Success(globalId);
}

Result<std::vector<std::string>> BimAuthoring::RouteAroundClash(
    IfcDocument& doc,
    std::string_view clashId,
    double extraClearanceM) {
    const auto clashes = doc.DetectClashes(true, 0.0);
    for (const auto& c : clashes) {
        if (c.id != clashId) continue;
        const auto elA = doc.FindElement(c.elementAGlobalId);
        const auto elB = doc.FindElement(c.elementBGlobalId);
        if (!elA || !elB) return Result<std::vector<std::string>>::Failure("Clash elements missing.");
        const bool moveB = (elB->discipline == IfcDiscipline::MEP) || (elA->discipline != IfcDiscipline::MEP);
        const IfcElement& fixed = moveB ? *elA : *elB;
        const IfcElement mep = moveB ? *elB : *elA;

        const double h = mep.bounds.SizeZ();
        const double zNewTop = fixed.bounds.min.z - extraClearanceM;
        const double zNewBot = zNewTop - h;
        if (zNewBot <= 0.2) {
            return Result<std::vector<std::string>>::Failure("Insufficient headroom to route below obstructing element.");
        }

        const bool alongX = mep.bounds.SizeX() >= mep.bounds.SizeY();
        const double w = alongX ? mep.bounds.SizeY() : mep.bounds.SizeX();
        const double margin = 0.25;
        std::vector<Vec3> pts;
        if (alongX) {
            const double yc = mep.bounds.Center().y;
            const double zc = mep.bounds.Center().z;
            const double zLow = (zNewBot + zNewTop) * 0.5;
            pts = {
                {mep.bounds.min.x, yc, zc},
                {fixed.bounds.min.x - margin, yc, zc},
                {fixed.bounds.min.x - margin, yc, zLow},
                {fixed.bounds.max.x + margin, yc, zLow},
                {fixed.bounds.max.x + margin, yc, zc},
                {mep.bounds.max.x, yc, zc},
            };
        } else {
            const double xc = mep.bounds.Center().x;
            const double zc = mep.bounds.Center().z;
            const double zLow = (zNewBot + zNewTop) * 0.5;
            pts = {
                {xc, mep.bounds.min.y, zc},
                {xc, fixed.bounds.min.y - margin, zc},
                {xc, fixed.bounds.min.y - margin, zLow},
                {xc, fixed.bounds.max.y + margin, zLow},
                {xc, fixed.bounds.max.y + margin, zc},
                {xc, mep.bounds.max.y, zc},
            };
        }
        doc.RemoveElement(mep.globalId, false);
        return AddMepRun(doc, mep.globalId + "_RR", mep.levelGlobalId, mep.type, pts, w, h, mep.materialName, mep.name);
    }
    return Result<std::vector<std::string>>::Failure("Clash not found: " + std::string(clashId));
}

Result<std::string> BimAuthoring::AddMepFixture(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& name,
    const std::string& levelGlobalId,
    const std::string& fixtureKind,
    const Vec3& center,
    double sizeX,
    double sizeY,
    double heightM,
    const std::string& material) {
    if (!doc.FindLevel(levelGlobalId)) {
        return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    }
    Aabb3 bb{
        {center.x - sizeX * 0.5, center.y - sizeY * 0.5, center.z - heightM * 0.5},
        {center.x + sizeX * 0.5, center.y + sizeY * 0.5, center.z + heightM * 0.5},
    };
    doc.AddElement({globalId, name, IfcElementType::Generic, IfcDiscipline::MEP,
                    levelGlobalId, "", material, "", BimPhase::NewConstruction, bb,
                    {{"FixtureKind", fixtureKind}}});
    return Result<std::string>::Success(globalId);
}

Result<std::vector<std::string>> BimAuthoring::AutoArrayRoomFixtures(
    IfcDocument& doc,
    const std::string& spaceGlobalId,
    const std::string& fixtureKind,
    double spacingXM,
    double spacingYM) {
    const auto sp = doc.FindElement(spaceGlobalId);
    if (!sp || sp->type != IfcElementType::Space) {
        return Result<std::vector<std::string>>::Failure("Space not found: " + spaceGlobalId);
    }
    const double sx = std::max(1.0, spacingXM);
    const double sy = std::max(1.0, spacingYM);
    const double zMount = sp->bounds.max.z - 0.10;
    std::vector<std::string> ids;
    int idx = 1;
    for (double x = sp->bounds.min.x + sx * 0.5; x < sp->bounds.max.x - 0.3; x += sx) {
        for (double y = sp->bounds.min.y + sy * 0.5; y < sp->bounds.max.y - 0.3; y += sy) {
            const std::string id = spaceGlobalId + "_" + fixtureKind + "_" + std::to_string(idx++);
            const auto res = AddMepFixture(doc, id, fixtureKind + " " + std::to_string(idx - 1),
                                           sp->levelGlobalId, fixtureKind, {x, y, zMount});
            if (res.ok) ids.push_back(res.value);
        }
    }
    return Result<std::vector<std::string>>::Success(std::move(ids));
}

Result<std::string> BimAuthoring::OffsetWall(
    IfcDocument& doc,
    std::string_view sourceWallId,
    const std::string& newWallId,
    double offsetM) {
    const auto src = doc.FindElement(sourceWallId);
    if (!src || src->type != IfcElementType::Wall) {
        return Result<std::string>::Failure("Wall not found: " + std::string(sourceWallId));
    }
    IfcElement copy = *src;
    copy.globalId = newWallId;
    copy.name = src->name + " (Offset)";
    if (src->bounds.SizeX() >= src->bounds.SizeY()) {
        copy.bounds.min.y += offsetM;
        copy.bounds.max.y += offsetM;
    } else {
        copy.bounds.min.x += offsetM;
        copy.bounds.max.x += offsetM;
    }
    doc.AddElement(copy);
    return Result<std::string>::Success(newWallId);
}

Result<std::pair<std::string, std::string>> BimAuthoring::SplitWallMidpoint(
    IfcDocument& doc,
    std::string_view wallGlobalId) {
    const auto src = doc.FindElement(wallGlobalId);
    if (!src || src->type != IfcElementType::Wall) {
        return Result<std::pair<std::string, std::string>>::Failure("Wall not found: " + std::string(wallGlobalId));
    }
    const bool alongX = src->bounds.SizeX() >= src->bounds.SizeY();
    const double mid = alongX ? src->bounds.Center().x : src->bounds.Center().y;
    const std::string idA = std::string(wallGlobalId) + "_A";
    const std::string idB = std::string(wallGlobalId) + "_B";
    IfcElement a = *src; a.globalId = idA; a.name = src->name + " A";
    IfcElement b = *src; b.globalId = idB; b.name = src->name + " B";
    if (alongX) { a.bounds.max.x = mid; b.bounds.min.x = mid; }
    else        { a.bounds.max.y = mid; b.bounds.min.y = mid; }

    doc.RemoveElement(wallGlobalId, false);
    doc.AddElement(a);
    doc.AddElement(b);

    // Reassign any hosted doors/windows to the half containing their center
    for (auto el : doc.Elements()) {
        if (el.hostGlobalId != wallGlobalId) continue;
        const double c = alongX ? el.bounds.Center().x : el.bounds.Center().y;
        el.hostGlobalId = (c <= mid) ? idA : idB;
        doc.UpdateElement(el);
    }
    return Result<std::pair<std::string, std::string>>::Success({idA, idB});
}

Result<std::string> BimAuthoring::AddRamp(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& name,
    const std::string& levelGlobalId,
    const Vec3& startXY,
    double lengthM,
    double widthM,
    double riseM) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    if (lengthM <= 0.1 || widthM <= 0.1) return Result<std::string>::Failure("Invalid ramp dimensions.");
    const double slopePct = (std::abs(riseM) / lengthM) * 100.0;
    Aabb3 bb{{startXY.x, startXY.y, lvl->elevationMeters},
             {startXY.x + lengthM, startXY.y + widthM, lvl->elevationMeters + std::max(0.15, riseM)}};
    std::ostringstream sl;
    sl << std::fixed << std::setprecision(2) << slopePct;
    doc.AddElement({globalId, name, IfcElementType::Generic, IfcDiscipline::Architecture,
                    levelGlobalId, "", "Concrete C30", "", BimPhase::NewConstruction, bb,
                    {{"RampSlopePct", sl.str()}}});
    return Result<std::string>::Success(globalId);
}

Result<int> BimAuthoring::GenerateBayGrid(
    IfcDocument& doc,
    int baysX,
    int baysY,
    double spanXM,
    double spanYM,
    int stories,
    double storyHeightM) {
    if (baysX < 1 || baysY < 1 || stories < 1) {
        return Result<int>::Failure("Bay counts and story count must be >= 1.");
    }
    int created = 0;
    for (int s = 0; s <= stories; ++s) {
        const std::string lid = "BAY_L" + std::to_string(s + 1);
        if (!doc.FindLevel(lid)) {
            doc.AddLevel({lid, "Bay Level " + std::to_string(s + 1), s * storyHeightM});
        }
    }
    for (int ix = 0; ix <= baysX; ++ix) {
        const double x = ix * spanXM;
        for (int iy = 0; iy <= baysY; ++iy) {
            const double y = iy * spanYM;
            const std::string cid = "BG_COL_" + std::to_string(ix) + "_" + std::to_string(iy);
            if (AddStructuralColumn(doc, cid, "Bay Column", "BAY_L1",
                                    "BAY_L" + std::to_string(stories + 1), x, y, 0.32).ok) ++created;
            const std::string fid = "BG_FTG_" + std::to_string(ix) + "_" + std::to_string(iy);
            if (AddFooting(doc, fid, "Bay Footing", "BAY_L1", x, y, 1.4, 1.4, 0.5).ok) ++created;
        }
    }
    for (int s = 1; s <= stories; ++s) {
        const std::string lid = "BAY_L" + std::to_string(s + 1);
        for (int ix = 0; ix < baysX; ++ix) {
            for (int iy = 0; iy <= baysY; ++iy) {
                const std::string bid = "BG_BMX_" + std::to_string(s) + "_" + std::to_string(ix) + "_" + std::to_string(iy);
                if (AddStructuralBeam(doc, bid, "Bay Beam X", lid,
                                      {ix * spanXM, iy * spanYM, 0.0}, {(ix + 1) * spanXM, iy * spanYM, 0.0}).ok) ++created;
            }
        }
    }
    return Result<int>::Success(created);
}

Result<std::vector<std::string>> BimAuthoring::AddParapetWalls(
    IfcDocument& doc,
    std::string_view roofGlobalId,
    double parapetHeightM,
    double thicknessM) {
    const auto roof = doc.FindElement(roofGlobalId);
    if (!roof) return Result<std::vector<std::string>>::Failure("Roof not found: " + std::string(roofGlobalId));
    const double z0 = roof->bounds.max.z;
    const double z1 = z0 + parapetHeightM;
    const auto& b = roof->bounds;
    const std::string p = std::string(roofGlobalId) + "_PAR_";
    const std::vector<std::pair<std::string, Aabb3>> sides = {
        {p + "S", {{b.min.x, b.min.y, z0}, {b.max.x, b.min.y + thicknessM, z1}}},
        {p + "N", {{b.min.x, b.max.y - thicknessM, z0}, {b.max.x, b.max.y, z1}}},
        {p + "W", {{b.min.x, b.min.y + thicknessM, z0}, {b.min.x + thicknessM, b.max.y - thicknessM, z1}}},
        {p + "E", {{b.max.x - thicknessM, b.min.y + thicknessM, z0}, {b.max.x, b.max.y - thicknessM, z1}}},
    };
    std::vector<std::string> ids;
    for (const auto& [id, bb] : sides) {
        doc.AddElement({id, "Parapet Wall", IfcElementType::Wall, IfcDiscipline::Architecture,
                        roof->levelGlobalId, "", "CMU 200mm", "WT-CMU200", BimPhase::NewConstruction, bb, {}});
        ids.push_back(id);
    }
    return Result<std::vector<std::string>>::Success(std::move(ids));
}

Result<std::vector<std::string>> BimAuthoring::AddElevatorCore(
    IfcDocument& doc,
    const std::string& idPrefix,
    double minX,
    double minY,
    double widthM,
    double depthM,
    double thicknessM) {
    double z0 = 0.0, z1 = 7.2;
    if (!doc.Levels().empty()) {
        z0 = doc.Levels().front().elevationMeters;
        z1 = doc.Levels().back().elevationMeters;
    }
    const std::string lvl = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    const std::vector<std::pair<std::string, Aabb3>> walls = {
        {idPrefix + "_W", {{minX, minY, z0}, {minX + thicknessM, minY + depthM, z1}}},
        {idPrefix + "_E", {{minX + widthM - thicknessM, minY, z0}, {minX + widthM, minY + depthM, z1}}},
        {idPrefix + "_N", {{minX + thicknessM, minY + depthM - thicknessM, z0}, {minX + widthM - thicknessM, minY + depthM, z1}}},
    };
    std::vector<std::string> ids;
    for (const auto& [id, bb] : walls) {
        doc.AddElement({id, "Elevator Core Wall", IfcElementType::Wall, IfcDiscipline::Structure,
                        lvl, "", "Concrete C30", "", BimPhase::NewConstruction, bb, {{"FireRating", "2HR"}}});
        ids.push_back(id);
    }
    return Result<std::vector<std::string>>::Success(std::move(ids));
}

Result<std::vector<std::string>> BimAuthoring::AddXBrace(
    IfcDocument& doc,
    const std::string& idPrefix,
    const std::string& levelGlobalId,
    const Vec3& startXY,
    const Vec3& endXY,
    double heightM) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) return Result<std::vector<std::string>>::Failure("Level not found: " + levelGlobalId);
    const double z0 = lvl->elevationMeters;
    const double z1 = z0 + heightM;
    const double x0 = std::min(startXY.x, endXY.x);
    const double x1 = std::max(startXY.x, endXY.x);
    const double y0 = std::min(startXY.y, endXY.y);
    const double y1 = std::max(startXY.y, endXY.y);
    const std::string idA = idPrefix + "_D1";
    const std::string idB = idPrefix + "_D2";
    doc.AddElement({idA, "Steel X-Brace A", IfcElementType::Beam, IfcDiscipline::Structure,
                    levelGlobalId, "", "Steel A992", "BM-W14X22", BimPhase::NewConstruction,
                    {{x0, y0 - 0.08, z0}, {x1, y1 + 0.08, z1}}, {{"BraceDiag", "A"}}});
    doc.AddElement({idB, "Steel X-Brace B", IfcElementType::Beam, IfcDiscipline::Structure,
                    levelGlobalId, "", "Steel A992", "BM-W14X22", BimPhase::NewConstruction,
                    {{x0, y0 - 0.08, z0}, {x1, y1 + 0.08, z1}}, {{"BraceDiag", "B"}}});
    return Result<std::vector<std::string>>::Success({idA, idB});
}

} // namespace spark3d::bim
