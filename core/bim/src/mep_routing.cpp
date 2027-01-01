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

namespace {

/// Leads a duct or a pipe around obstacles
class Routing {
public:
    Routing(IfcDocument& doc, const std::string& routePrefix, const std::string& levelGlobalId, IfcElementType kind,
            const Vec3& start, const Vec3& end, double sizeM, double verticalClearanceOffsetM)
        : doc_(doc),
          routePrefix_(routePrefix),
          levelGlobalId_(levelGlobalId),
          kind_(kind),
          start_(start),
          end_(end),
          sizeM_(sizeM),
          verticalClearanceOffsetM_(verticalClearanceOffsetM) {}

    Result<MepRouteResult> Run();

private:
    void FindWay();
    void AddPieces();

    IfcDocument& doc_;
    const std::string& routePrefix_;
    const std::string& levelGlobalId_;
    IfcElementType kind_;
    const Vec3& start_;
    const Vec3& end_;
    double sizeM_;
    double verticalClearanceOffsetM_;
    double half_ = 0.0;
    MepRouteResult res_;
    bool isDuct_ = false;
    std::string mat_;
    std::string prevSegId_;
};

Result<MepRouteResult> Routing::Run() {
    if (!doc_.FindLevel(levelGlobalId_)) {
        return Result<MepRouteResult>::Failure("Level not found: " + levelGlobalId_);
    }
    if (kind_ != IfcElementType::Duct && kind_ != IfcElementType::Pipe) {
        return Result<MepRouteResult>::Failure("MEP route kind must be Duct or Pipe.");
    }
    if (sizeM_ <= 0.02) {
        return Result<MepRouteResult>::Failure("MEP route size must be > 0.02 m.");
    }

    FindWay();

    isDuct_ = (kind_ == IfcElementType::Duct);
    mat_ = isDuct_ ? "Galvanized Steel" : "Copper Pipe";

    AddPieces();

    res_.estimatedPressureDropPa = MepRouter::EstimatePressureDropPa(
        res_.totalLengthM, res_.elbowCount, sizeM_, isDuct_);
    return Result<MepRouteResult>::Success(std::move(res_));
}

void Routing::FindWay() {
    // Build BVH over solid structural obstacles (beams & columns)
    std::vector<IfcElement> obstacles;
    for (const auto& el : doc_.Elements()) {
        if (el.type == IfcElementType::Beam || el.type == IfcElementType::Column) {
            obstacles.push_back(el);
        }
    }
    BimSpatialIndex bvh;
    bvh.Build(obstacles);

    half_ = sizeM_ * 0.5;
    res_.routePrefix = routePrefix_;

    // Candidate 1: X-then-Y-then-Z Manhattan path
    std::vector<Vec3> candXY = DedupeWaypoints({
        start_,
        {end_.x, start_.y, start_.z},
        {end_.x, end_.y, start_.z},
        end_,
    });
    // Candidate 2: Y-then-X-then-Z Manhattan path
    std::vector<Vec3> candYX = DedupeWaypoints({
        start_,
        {start_.x, end_.y, start_.z},
        {end_.x, end_.y, start_.z},
        end_,
    });

    auto pathCollides = [&](const std::vector<Vec3>& path) {
        for (std::size_t i = 0; i + 1 < path.size(); ++i) {
            if (SegmentHitsObstacle(bvh, path[i], path[i + 1], half_)) return true;
        }
        return false;
    };

    if (!pathCollides(candXY)) {
        res_.waypoints = std::move(candXY);
    } else if (!pathCollides(candYX)) {
        res_.waypoints = std::move(candYX);
        res_.avoidedObstacles = true;
    } else {
        // Drop or lift vertically by clearance offset to clear structural beam/column band
        const double zDrop = std::max(0.5, start_.z - verticalClearanceOffsetM_);
        std::vector<Vec3> candDrop = DedupeWaypoints({
            start_,
            {start_.x, start_.y, zDrop},
            {end_.x, start_.y, zDrop},
            {end_.x, end_.y, zDrop},
            end_,
        });
        res_.waypoints = std::move(candDrop);
        res_.avoidedObstacles = true;
    }
}

void Routing::AddPieces() {
    for (std::size_t i = 0; i + 1 < res_.waypoints.size(); ++i) {
        const auto& a = res_.waypoints[i];
        const auto& b = res_.waypoints[i + 1];
        res_.totalLengthM += std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);

        IfcElement seg;
        seg.globalId = routePrefix_ + "_SEG_" + std::to_string(i + 1);
        seg.name = (isDuct_ ? "Routed Duct " : "Routed Pipe ") + std::to_string(i + 1);
        seg.type = kind_;
        seg.discipline = IfcDiscipline::MEP;
        seg.levelGlobalId = levelGlobalId_;
        seg.materialName = mat_;
        seg.hostGlobalId = prevSegId_;
        seg.bounds = {
            {std::min(a.x, b.x) - half_, std::min(a.y, b.y) - half_, std::min(a.z, b.z) - half_},
            {std::max(a.x, b.x) + half_, std::max(a.y, b.y) + half_, std::max(a.z, b.z) + half_},
        };
        seg.properties["RoutePrefix"] = routePrefix_;
        seg.properties["PortSizeM"] = NumberText(sizeM_);
        doc_.AddElement(seg);
        res_.segmentIds.push_back(seg.globalId);
        prevSegId_ = seg.globalId;

        // Place automatic 90-degree elbow fitting at interior bends
        if (i + 2 < res_.waypoints.size()) {
            const double fHalf = half_ * 1.15;
            IfcElement elbow;
            elbow.globalId = routePrefix_ + "_ELB_" + std::to_string(i + 1);
            elbow.name = isDuct_ ? "90° Duct Elbow" : "90° Pipe Elbow";
            elbow.type = kind_;
            elbow.discipline = IfcDiscipline::MEP;
            elbow.levelGlobalId = levelGlobalId_;
            elbow.materialName = mat_;
            elbow.hostGlobalId = seg.globalId;
            elbow.bounds = {
                {b.x - fHalf, b.y - fHalf, b.z - fHalf},
                {b.x + fHalf, b.y + fHalf, b.z + fHalf},
            };
            elbow.properties["FittingKind"] = "Elbow90";
            elbow.properties["RoutePrefix"] = routePrefix_;
            doc_.AddElement(elbow);
            res_.fittingIds.push_back(elbow.globalId);
            ++res_.elbowCount;
        }
    }
}

} // namespace

Result<MepRouteResult> MepRouter::RouteOrthogonal(
    IfcDocument& doc,
    const std::string& routePrefix,
    const std::string& levelGlobalId,
    IfcElementType kind,
    const Vec3& start,
    const Vec3& end,
    double sizeM,
    double verticalClearanceOffsetM) {
    return Routing(doc, routePrefix, levelGlobalId, kind, start, end, sizeM, verticalClearanceOffsetM).Run();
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
