#include "spark3d/bim/mep_routing.hpp"
#include "spark3d/bim/spatial_index.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::bim {

namespace {

bool SegmentHitsObstacle(const BimSpatialIndex& bvh, const Vec3& a, const Vec3& b, double halfSize) {
    const Aabb3 segBox{
        {std::min(a.x, b.x) - halfSize, std::min(a.y, b.y) - halfSize, std::min(a.z, b.z) - halfSize},
        {std::max(a.x, b.x) + halfSize, std::max(a.y, b.y) + halfSize, std::max(a.z, b.z) + halfSize},
    };
    return !bvh.QueryAabb(segBox).empty();
}

std::vector<Vec3> DedupeWaypoints(const std::vector<Vec3>& pts) {
    std::vector<Vec3> out;
    for (const auto& p : pts) {
        if (out.empty()) {
            out.push_back(p);
            continue;
        }
        const auto& prev = out.back();
        if (std::hypot(p.x - prev.x, p.y - prev.y, p.z - prev.z) > 0.02) {
            out.push_back(p);
        }
    }
    return out;
}

} // namespace

double MepRouter::EstimatePressureDropPa(
    double totalLengthM,
    std::size_t elbowCount,
    double sizeM,
    bool isDuct) {
    const double d = std::max(0.05, sizeM);
    // Approximate velocity & fluid density (air duct vs water pipe)
    const double rho = isDuct ? 1.2 : 998.0;
    const double vel = isDuct ? 6.0 : 1.5;
    const double f = isDuct ? 0.020 : 0.024;
    const double kElbow = isDuct ? 0.35 : 0.90;
    const double qDyn = 0.5 * rho * vel * vel;
    const double major = f * (std::max(0.0, totalLengthM) / d) * qDyn;
    const double minor = static_cast<double>(elbowCount) * kElbow * qDyn;
    return major + minor;
}

Result<MepRouteResult> MepRouter::RouteOrthogonal(
    IfcDocument& doc,
    const std::string& routePrefix,
    const std::string& levelGlobalId,
    IfcElementType kind,
    const Vec3& start,
    const Vec3& end,
    double sizeM,
    double verticalClearanceOffsetM) {
    if (!doc.FindLevel(levelGlobalId)) {
        return Result<MepRouteResult>::Failure("Level not found: " + levelGlobalId);
    }
    if (kind != IfcElementType::Duct && kind != IfcElementType::Pipe) {
        return Result<MepRouteResult>::Failure("MEP route kind must be Duct or Pipe.");
    }
    if (sizeM <= 0.02) {
        return Result<MepRouteResult>::Failure("MEP route size must be > 0.02 m.");
    }

    // Build BVH over solid structural obstacles (beams & columns)
    std::vector<IfcElement> obstacles;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Beam || el.type == IfcElementType::Column) {
            obstacles.push_back(el);
        }
    }
    BimSpatialIndex bvh;
    bvh.Build(obstacles);

    const double half = sizeM * 0.5;
    MepRouteResult res;
    res.routePrefix = routePrefix;

    // Candidate 1: X-then-Y-then-Z Manhattan path
    std::vector<Vec3> candXY = DedupeWaypoints({
        start,
        {end.x, start.y, start.z},
        {end.x, end.y, start.z},
        end,
    });
    // Candidate 2: Y-then-X-then-Z Manhattan path
    std::vector<Vec3> candYX = DedupeWaypoints({
        start,
        {start.x, end.y, start.z},
        {end.x, end.y, start.z},
        end,
    });

    auto pathCollides = [&](const std::vector<Vec3>& path) {
        for (std::size_t i = 0; i + 1 < path.size(); ++i) {
            if (SegmentHitsObstacle(bvh, path[i], path[i + 1], half)) return true;
        }
        return false;
    };

    if (!pathCollides(candXY)) {
        res.waypoints = std::move(candXY);
    } else if (!pathCollides(candYX)) {
        res.waypoints = std::move(candYX);
        res.avoidedObstacles = true;
    } else {
        // Drop or lift vertically by clearance offset to clear structural beam/column band
        const double zDrop = std::max(0.5, start.z - verticalClearanceOffsetM);
        std::vector<Vec3> candDrop = DedupeWaypoints({
            start,
            {start.x, start.y, zDrop},
            {end.x, start.y, zDrop},
            {end.x, end.y, zDrop},
            end,
        });
        res.waypoints = std::move(candDrop);
        res.avoidedObstacles = true;
    }

    const bool isDuct = (kind == IfcElementType::Duct);
    const std::string mat = isDuct ? "Galvanized Steel" : "Copper Pipe";
    std::string prevSegId;

    for (std::size_t i = 0; i + 1 < res.waypoints.size(); ++i) {
        const auto& a = res.waypoints[i];
        const auto& b = res.waypoints[i + 1];
        res.totalLengthM += std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);

        IfcElement seg;
        seg.globalId = routePrefix + "_SEG_" + std::to_string(i + 1);
        seg.name = (isDuct ? "Routed Duct " : "Routed Pipe ") + std::to_string(i + 1);
        seg.type = kind;
        seg.discipline = IfcDiscipline::MEP;
        seg.levelGlobalId = levelGlobalId;
        seg.materialName = mat;
        seg.hostGlobalId = prevSegId;
        seg.bounds = {
            {std::min(a.x, b.x) - half, std::min(a.y, b.y) - half, std::min(a.z, b.z) - half},
            {std::max(a.x, b.x) + half, std::max(a.y, b.y) + half, std::max(a.z, b.z) + half},
        };
        seg.properties["RoutePrefix"] = routePrefix;
        seg.properties["PortSizeM"] = NumberText(sizeM);
        doc.AddElement(seg);
        res.segmentIds.push_back(seg.globalId);
        prevSegId = seg.globalId;

        // Place automatic 90-degree elbow fitting at interior bends
        if (i + 2 < res.waypoints.size()) {
            const double fHalf = half * 1.15;
            IfcElement elbow;
            elbow.globalId = routePrefix + "_ELB_" + std::to_string(i + 1);
            elbow.name = isDuct ? "90° Duct Elbow" : "90° Pipe Elbow";
            elbow.type = kind;
            elbow.discipline = IfcDiscipline::MEP;
            elbow.levelGlobalId = levelGlobalId;
            elbow.materialName = mat;
            elbow.hostGlobalId = seg.globalId;
            elbow.bounds = {
                {b.x - fHalf, b.y - fHalf, b.z - fHalf},
                {b.x + fHalf, b.y + fHalf, b.z + fHalf},
            };
            elbow.properties["FittingKind"] = "Elbow90";
            elbow.properties["RoutePrefix"] = routePrefix;
            doc.AddElement(elbow);
            res.fittingIds.push_back(elbow.globalId);
            ++res.elbowCount;
        }
    }

    res.estimatedPressureDropPa = EstimatePressureDropPa(
        res.totalLengthM, res.elbowCount, sizeM, isDuct);
    return Result<MepRouteResult>::Success(std::move(res));
}

Result<std::string> MepRouter::AddTeeFitting(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& levelGlobalId,
    IfcElementType kind,
    const Vec3& center,
    double mainSizeM,
    double branchSizeM) {
    if (!doc.FindLevel(levelGlobalId)) {
        return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    }
    const double h = std::max(0.04, std::max(mainSizeM, branchSizeM) * 0.6);
    IfcElement el;
    el.globalId = globalId;
    el.name = (kind == IfcElementType::Duct) ? "Duct Tee Fitting" : "Pipe Tee Fitting";
    el.type = kind;
    el.discipline = IfcDiscipline::MEP;
    el.levelGlobalId = levelGlobalId;
    el.materialName = (kind == IfcElementType::Duct) ? "Galvanized Steel" : "Copper Pipe";
    el.bounds = {{center.x - h, center.y - h, center.z - h}, {center.x + h, center.y + h, center.z + h}};
    el.properties["FittingKind"] = "Tee";
    el.properties["MainSizeM"] = NumberText(mainSizeM);
    el.properties["BranchSizeM"] = NumberText(branchSizeM);
    doc.AddElement(el);
    return Result<std::string>::Success(globalId);
}

Result<std::string> MepRouter::AddReducerFitting(
    IfcDocument& doc,
    const std::string& globalId,
    const std::string& levelGlobalId,
    IfcElementType kind,
    const Vec3& center,
    double sizeAM,
    double sizeBM,
    double lengthM) {
    if (!doc.FindLevel(levelGlobalId)) {
        return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    }
    const double hx = std::max(0.05, lengthM * 0.5);
    const double h = std::max(0.04, std::max(sizeAM, sizeBM) * 0.55);
    IfcElement el;
    el.globalId = globalId;
    el.name = (kind == IfcElementType::Duct) ? "Duct Reducer" : "Pipe Reducer";
    el.type = kind;
    el.discipline = IfcDiscipline::MEP;
    el.levelGlobalId = levelGlobalId;
    el.materialName = (kind == IfcElementType::Duct) ? "Galvanized Steel" : "Copper Pipe";
    el.bounds = {{center.x - hx, center.y - h, center.z - h}, {center.x + hx, center.y + h, center.z + h}};
    el.properties["FittingKind"] = "Reducer";
    el.properties["SizeAM"] = NumberText(sizeAM);
    el.properties["SizeBM"] = NumberText(sizeBM);
    doc.AddElement(el);
    return Result<std::string>::Success(globalId);
}

} // namespace spark3d::bim
