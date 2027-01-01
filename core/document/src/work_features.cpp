// Where work planes, work axes and work points lie.
#include "feature_support.hpp"
#include "spark3d/document/hole_place.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "surface_operations.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace spark3d::document::support {

namespace {

using Place = kernel::Result<Plane3>;
using kernel::EdgeCurveType;

constexpr double kNear = 1.0e-4;  // mm
constexpr double kAlong = 1.0e-6; // Between directions of length one

Place At(const Vec3& origin, const Vec3& normal) {
    return Place::Success({origin, normal, AnyPerpendicular(normal)});
}

Vec3 Turned(const Vec3& v, const Vec3& axis, double degrees) {
    const double angle = degrees / kDegrees;
    return v * std::cos(angle) + Cross(axis, v) * std::sin(angle) + axis * (Dot(axis, v) * (1.0 - std::cos(angle)));
}

/// The line that two planes share, through its point nearest to the first plane's origin.
kernel::Result<Axis3> SharedLine(const Plane3& a, const Plane3& b) {
    using Out = kernel::Result<Axis3>;
    const Vec3 along = Cross(a.normal, b.normal);
    const double square = Dot(along, along);
    if (square < kAlong * kAlong) {
        return Out::Failure("The two planes are parallel, so they never meet");
    }
    const Vec3 on = (Cross(b.normal, along) * Dot(a.normal, a.origin) + Cross(along, a.normal) * Dot(b.normal, b.origin)) *
                    (1.0 / square);
    const Vec3 way = UnitOr(along, {0, 0, 1});
    return Out::Success({on + way * Dot(a.origin - on, way), way});
}

/// The edges in f.targetEdgeIds, which must be `count`.
kernel::Result<std::vector<kernel::EdgeInfo>> EdgesOf(const FeatureNode& f, const FeatureContext& context, std::size_t count) {
    using Out = kernel::Result<std::vector<kernel::EdgeInfo>>;
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape || !body.edges) {
        return Out::Failure(BodyMissing(f.targetBodyId));
    }
    if (f.targetEdgeIds.size() != count) {
        return Out::Failure(count == 1 ? "Select one edge" : "Select two edges of the same body");
    }
    std::vector<kernel::EdgeInfo> found;
    for (const auto& id : f.targetEdgeIds) {
        const auto edge = std::find_if(body.edges->begin(), body.edges->end(), [&](const EdgeRef& e) { return e.id == id; });
        if (edge == body.edges->end()) {
            return Out::Failure("Edge not found: '" + id + "'");
        }
        found.push_back(edge->info);
    }
    return Out::Success(std::move(found));
}

/// The line through the one edge in f.targetEdgeIds.
kernel::Result<Axis3> StraightEdge(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<Axis3>;
    const auto edges = EdgesOf(f, context, 1);
    if (!edges) {
        return Out::Failure(edges.error);
    }
    const auto& edge = edges.value.front();
    if (edge.curveType != EdgeCurveType::Line) {
        return Out::Failure("Select a straight edge");
    }
    return Out::Success({edge.start, UnitOr(edge.end - edge.start, {0, 0, 1})});
}

/// The work points in f.referenceFeatureIds.
kernel::Result<std::vector<Vec3>> PointsOf(const FeatureNode& f, const FeatureContext& context, std::size_t count) {
    using Out = kernel::Result<std::vector<Vec3>>;
    if (f.referenceFeatureIds.size() != count) {
        return Out::Failure(count == 2 ? "Select two points" : "Select three points");
    }
    std::vector<Vec3> found;
    for (const auto& id : f.referenceFeatureIds) {
        if (id == kCenterPoint) {
            found.push_back({});
            continue;
        }
        const auto* point = FindActive(id, context, FeatureType::WorkPoint);
        if (!point) {
            return Out::Failure("Work point not found: '" + id + "'");
        }
        const auto place = GetInt(*point, param::kKind, 0) == 0 ? WorkPointOf(*point, context) : Place::Success(point->plane);
        if (!place) {
            return Out::Failure(place.error);
        }
        found.push_back(place.value.origin);
    }
    return Out::Success(std::move(found));
}

/// The flat face in f.targetFaceId.
Place FirstPlane(const FeatureNode& f, const FeatureContext& context) {
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
    return target.face ? Place::Success(PlaneOfFace(target.face->info)) : Place::Failure(target.error);
}
Place SecondPlane(const FeatureNode& f, const FeatureContext& context) {
    return ToolPlane(f, context, StandardPlane::XY);
}

Place AngledPlane(const FeatureNode& f, const FeatureContext& context) {
    const auto from = SecondPlane(f, context);
    if (!from) {
        return from;
    }
    const auto edge = StraightEdge(f, context);
    if (!edge) {
        return Place::Failure(edge.error);
    }
    const Vec3& way = edge.value.direction;
    if (std::abs(Dot(way, from.value.normal)) > kAlong) {
        return Place::Failure("Select an edge that runs along the plane");
    }
    return Place::Success({edge.value.origin, Turned(from.value.normal, way, Get(f, param::kAngleDeg, 45.0)), way});
}

Place MidwayPlane(const FeatureNode& f, const FeatureContext& context) {
    const auto a = FirstPlane(f, context);
    if (!a) {
        return a;
    }
    const auto b = SecondPlane(f, context);
    if (!b) {
        return b;
    }
    if (const auto line = SharedLine(a.value, b.value)) { // Halves the angle between them
        return Place::Success({line.value.origin, UnitOr(a.value.normal - b.value.normal, a.value.normal), line.value.direction});
    }
    Plane3 plane = a.value;
    plane.origin = plane.origin + plane.normal * (Dot(b.value.origin - plane.origin, plane.normal) / 2.0);
    return Place::Success(plane);
}

Place PlaneThroughPoints(const FeatureNode& f, const FeatureContext& context) {
    const auto points = PointsOf(f, context, 3);
    if (!points) {
        return Place::Failure(points.error);
    }
    const Vec3 first = points.value[1] - points.value[0];
    const Vec3 second = points.value[2] - points.value[0];
    const Vec3 normal = Cross(first, second);
    if (Length(normal) <= kNear * std::max({Length(first), Length(second), kNear})) {
        return Place::Failure("The three points lie on one line");
    }
    return Place::Success({points.value[0], UnitOr(normal, {0, 0, 1}), UnitOr(first, {1, 0, 0})});
}

Place PlaneThroughEdges(const FeatureNode& f, const FeatureContext& context) {
    const auto edges = EdgesOf(f, context, 2);
    if (!edges) {
        return Place::Failure(edges.error);
    }
    const auto& a = edges.value[0];
    const auto& b = edges.value[1];
    if (a.curveType != EdgeCurveType::Line || b.curveType != EdgeCurveType::Line) {
        return Place::Failure("Select two straight edges");
    }
    const Vec3 way = UnitOr(a.end - a.start, {1, 0, 0});
    const Vec3 other = UnitOr(b.end - b.start, {1, 0, 0});
    Vec3 normal = Cross(way, other);
    if (Length(normal) < kAlong) {
        normal = Cross(way, b.start - a.start);
        if (Length(normal) < kNear) {
            return Place::Failure("The two edges lie on one line");
        }
    }
    normal = UnitOr(normal, {0, 0, 1});
    if (std::abs(Dot(b.start - a.start, normal)) > kNear) {
        return Place::Failure("No plane goes through both edges");
    }
    return Place::Success({a.start, normal, way});
}

Place TangentPlane(const FeatureNode& f, const FeatureContext& context) {
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
    if (!target.face) {
        return Place::Failure(target.error);
    }
    const auto round = kernel::DescribeCylinderFace(*target.body.shape, target.face->currentIndex);
    if (!round) {
        return Place::Failure("Select a round face");
    }
    const auto like = SecondPlane(f, context);
    if (!like) {
        return like;
    }
    const Vec3 way = UnitOr(round.value.axis.direction, {0, 0, 1});
    const Vec3 across = like.value.normal - way * Dot(like.value.normal, way);
    if (Length(across) < kAlong) {
        return Place::Failure("Select a plane that the axis of the round face doesn't cross at a right angle");
    }
    const Vec3 normal = Turned(UnitOr(across, {1, 0, 0}), way, Get(f, param::kAngleDeg, 0.0));
    const Vec3 middle = round.value.axis.origin + way * Dot(target.face->info.centroid - round.value.axis.origin, way);
    return Place::Success({middle + normal * round.value.radius, normal, way});
}

Place PlaneAcrossPath(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape || !body.edges) {
        return Place::Failure(BodyMissing(f.targetBodyId));
    }
    std::vector<int> edges;
    for (const auto& id : f.targetEdgeIds) {
        const auto edge = std::find_if(body.edges->begin(), body.edges->end(), [&](const EdgeRef& e) { return e.id == id; });
        if (edge == body.edges->end()) {
            return Place::Failure("Edge not found: '" + id + "'");
        }
        edges.push_back(edge->currentIndex);
    }
    if (edges.empty()) {
        return Place::Failure("Select the edges of the path");
    }
    const auto path = kernel::MakePathFromEdges(*body.shape, edges);
    if (!path) {
        return Place::Failure(path.error);
    }
    const double distance = Get(f, param::kDistance, 0.0);
    if (distance < 0.0) {
        return Place::Failure("The distance along the path can't be negative");
    }
    // Without a distance the points are spread over the path, and the first one is its start.
    const auto points = kernel::PointsAlong(path.value, 2, distance);
    if (!points) {
        return Place::Failure("The path is shorter than this distance");
    }
    const auto& point = distance > 0.0 ? points.value.back() : points.value.front();
    return At(point.at, point.direction);
}

/// Where the lines through two straight edges cross, or the end that two edges share.
Place Crossing(const kernel::EdgeInfo& a, const kernel::EdgeInfo& b) {
    for (const auto& p : {a.start, a.end}) {
        for (const auto& q : {b.start, b.end}) {
            if (Length(p - q) < kNear) {
                return At(p, {0, 0, 1});
            }
        }
    }
    if (a.curveType == EdgeCurveType::Line && b.curveType == EdgeCurveType::Line) {
        const Vec3 u = UnitOr(a.end - a.start, {1, 0, 0});
        const Vec3 v = UnitOr(b.end - b.start, {1, 0, 0});
        const Vec3 normal = Cross(u, v);
        const Vec3 between = b.start - a.start;
        if (Length(normal) > kAlong && std::abs(Dot(between, UnitOr(normal, {0, 0, 1}))) < kNear) {
            return At(a.start + u * (Dot(Cross(between, v), normal) / Dot(normal, normal)), {0, 0, 1});
        }
    }
    return Place::Failure("The two edges don't meet");
}

} // namespace

Place WorkPlaneOf(const FeatureNode& f, const FeatureContext& context) {
    if (f.type == FeatureType::WorkPlane) {
        switch (static_cast<WorkPlaneKind>(GetInt(f, param::kKind, 0))) {
        case WorkPlaneKind::Offset: break;
        case WorkPlaneKind::Angle: return AngledPlane(f, context);
        case WorkPlaneKind::Midway: return MidwayPlane(f, context);
        case WorkPlaneKind::ThreePoints: return PlaneThroughPoints(f, context);
        case WorkPlaneKind::TwoEdges: return PlaneThroughEdges(f, context);
        case WorkPlaneKind::Tangent: return TangentPlane(f, context);
        case WorkPlaneKind::AlongPath: return PlaneAcrossPath(f, context);
        default: return Place::Failure("Unknown kind of work plane");
        }
    }
    Plane3 plane = OriginPlane(GetInt(f, param::kPlane, static_cast<int>(StandardPlane::XY)));
    if (!f.targetFaceId.empty()) {
        const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
        const bool isRound = f.type == FeatureType::Sketch && target.face && target.face->info.surfaceType == kernel::FaceSurfaceType::Cylinder;
        const auto face = isRound ? PlaneOnRoundFace(*target.body.shape, target.face->currentIndex, Get(f, param::kAngleDeg, 0.0)) : FirstPlane(f, context);
        if (!face) {
            return face;
        }
        plane = face.value;
    } else if (f.type == FeatureType::Sketch && GetInt(f, param::kPlane, 0) == static_cast<int>(StandardPlane::Free)) {
        // The document writes the place it finds here back into `plane`. An offset would move it again at each rebuild.
        plane = f.plane;
        plane.normal = UnitOr(plane.normal, {0, 0, 1});
        return Place::Success(plane);
    }
    plane.origin = plane.origin + plane.normal * Get(f, param::kOffset, 0.0);
    return Place::Success(plane);
}

Place WorkAxisOf(const FeatureNode& f, const FeatureContext& context) {
    switch (static_cast<WorkAxisKind>(GetInt(f, param::kKind, 0))) {
    case WorkAxisKind::Standard: break;
    case WorkAxisKind::Edge: {
        const auto edges = EdgesOf(f, context, 1);
        if (!edges) {
            return Place::Failure(edges.error);
        }
        const auto& edge = edges.value.front();
        switch (edge.curveType) {
        case EdgeCurveType::Line: return At(edge.start, UnitOr(edge.end - edge.start, {0, 0, 1}));
        case EdgeCurveType::Circle: return At(edge.center, UnitOr(edge.axis, {0, 0, 1}));
        case EdgeCurveType::Other: break;
        }
        return Place::Failure("Select a straight or a round edge");
    }
    case WorkAxisKind::TwoPoints: {
        const auto points = PointsOf(f, context, 2);
        if (!points) {
            return Place::Failure(points.error);
        }
        const Vec3 way = points.value[1] - points.value[0];
        return Length(way) < kNear ? Place::Failure("The two points are at the same place")
                                   : At(points.value[0], UnitOr(way, {0, 0, 1}));
    }
    case WorkAxisKind::TwoPlanes: {
        const auto a = FirstPlane(f, context);
        if (!a) {
            return a;
        }
        const auto b = SecondPlane(f, context);
        if (!b) {
            return b;
        }
        const auto line = SharedLine(a.value, b.value);
        return line ? At(line.value.origin, line.value.direction) : Place::Failure(line.error);
    }
    default: return Place::Failure("Unknown kind of work axis");
    }
    if (!f.targetFaceId.empty()) {
        const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
        if (!target.face) {
            return Place::Failure(target.error);
        }
        const auto round = kernel::DescribeCylinderFace(*target.body.shape, target.face->currentIndex);
        return round ? At(round.value.axis.origin, UnitOr(round.value.axis.direction, {0, 0, 1}))
                     : Place::Failure("Select a cylindrical face for the work axis");
    }
    return At({Get(f, param::kDx, 0.0), Get(f, param::kDy, 0.0), Get(f, param::kDz, 0.0)},
              AxisDirection(GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z))));
}

Place WorkPointOf(const FeatureNode& f, const FeatureContext& context) {
    const auto kind = static_cast<WorkPointKind>(GetInt(f, param::kKind, 0));
    switch (kind) {
    case WorkPointKind::Coordinates:
        return At({Get(f, param::kDx, 0.0), Get(f, param::kDy, 0.0), Get(f, param::kDz, 0.0)}, {0, 0, 1});
    case WorkPointKind::OnEdge:
    case WorkPointKind::CircleCenter: {
        const auto edges = EdgesOf(f, context, 1);
        if (!edges) {
            return Place::Failure(edges.error);
        }
        const auto& edge = edges.value.front();
        if (kind == WorkPointKind::CircleCenter) {
            return edge.curveType == EdgeCurveType::Circle ? At(edge.center, {0, 0, 1}) : Place::Failure("Select a round edge");
        }
        switch (static_cast<PlaceOnEdge>(GetInt(f, param::kPosition, static_cast<int>(PlaceOnEdge::Middle)))) {
        case PlaceOnEdge::Start: return At(edge.start, {0, 0, 1});
        case PlaceOnEdge::End: return At(edge.end, {0, 0, 1});
        case PlaceOnEdge::Middle: break;
        }
        return At(edge.midpoint, {0, 0, 1});
    }
    case WorkPointKind::EdgesMeet: {
        const auto edges = EdgesOf(f, context, 2);
        return edges ? Crossing(edges.value[0], edges.value[1]) : Place::Failure(edges.error);
    }
    case WorkPointKind::LineAndPlane: {
        const auto line = StraightEdge(f, context);
        if (!line) {
            return Place::Failure(line.error);
        }
        const auto plane = SecondPlane(f, context);
        if (!plane) {
            return plane;
        }
        const double facing = Dot(line.value.direction, plane.value.normal);
        return std::abs(facing) < kAlong
                   ? Place::Failure("The edge runs along the plane, so it never meets it")
                   : At(line.value.origin + line.value.direction *
                                                (Dot(plane.value.origin - line.value.origin, plane.value.normal) / facing),
                        {0, 0, 1});
    }
    }
    return Place::Failure("Unknown kind of work point");
}

Place EarlierPlane(const FeatureNode& f, const FeatureContext& context) {
    return GetInt(f, param::kKind, 0) == 0 ? WorkPlaneOf(f, context) : Place::Success(f.plane);
}

kernel::Result<Axis3> EarlierAxis(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<Axis3>;
    const auto place = GetInt(f, param::kKind, 0) == 0 ? WorkAxisOf(f, context) : Place::Success(f.plane);
    return place ? Out::Success({place.value.origin, place.value.normal}) : Out::Failure(place.error);
}

} // namespace spark3d::document::support
