#include "spark3d/document/hole_place.hpp"

#include "feature_support.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::document {

using kernel::Vec3;
using namespace support;

std::optional<Vec3> AwayFromEdge(const kernel::Plane3& face, const Vec3& at, const kernel::EdgeInfo& edge) {
    const Vec3 along = edge.end - edge.start;
    const Vec3 flat = along - face.normal * Dot(along, face.normal);
    if (edge.curveType != kernel::EdgeCurveType::Line || Length(flat) < 1.0e-6) {
        return std::nullopt;
    }
    const Vec3 way = Cross(face.normal, UnitOr(flat, face.xDir));
    return Dot(at - edge.start, way) < 0.0 ? way * -1.0 : way;
}

kernel::Result<Vec3> PlaceHole(const kernel::Plane3& face, const Vec3& start, const std::vector<EdgeDistance>& edges) {
    using Out = kernel::Result<Vec3>;
    if (edges.size() > 2) {
        return Out::Failure("Two edges are enough to place a hole");
    }
    struct Side {
        Vec3 way;
        double move = 0.0; // From `start`
    };
    std::vector<Side> sides;
    for (const auto& [edge, distance] : edges) {
        if (edge.curveType == kernel::EdgeCurveType::Circle) {
            if (edges.size() > 1) {
                return Out::Failure("A round edge gives the center of the hole. Leave out the other edge");
            }
            if (Length(Cross(UnitOr(edge.axis, face.normal), face.normal)) > 1.0e-4) {
                return Out::Failure("The round edge must lie flat on the face, or in parallel to it");
            }
            return Out::Success(edge.center - face.normal * Dot(edge.center - face.origin, face.normal));
        }
        const auto way = AwayFromEdge(face, start, edge);
        if (!way) {
            return Out::Failure("Select a straight edge beside the hole, or a round edge for its center");
        }
        sides.push_back({*way, distance - Dot(start - edge.start, *way)});
    }
    if (sides.empty()) {
        return Out::Success(start);
    }
    if (sides.size() == 1) {
        return Out::Success(start + sides[0].way * sides[0].move);
    }
    const double lean = Dot(sides[0].way, sides[1].way);
    const double square = 1.0 - lean * lean;
    if (square < 1.0e-6) {
        return Out::Failure("The two edges run the same way, so they do not give a place. Select one that crosses");
    }
    return Out::Success(start + sides[0].way * ((sides[0].move - lean * sides[1].move) / square) +
                        sides[1].way * ((sides[1].move - lean * sides[0].move) / square));
}

kernel::Result<Vec3> PlaceHole(const FeatureNode& f, const BodyView& body, const kernel::Plane3& face) {
    std::vector<EdgeDistance> edges;
    for (const auto& id : f.targetEdgeIds) {
        const auto edge = std::find_if(body.edges->begin(), body.edges->end(), [&](const auto& each) { return each.id == id; });
        if (edge == body.edges->end()) {
            return kernel::Result<Vec3>::Failure("Edge not found: '" + id + "'");
        }
        edges.push_back({edge->info, Get(f, edges.empty() ? param::kEdgeDistance1 : param::kEdgeDistance2, 10.0)});
    }
    return PlaceHole(face, PointOnFace(f, face), edges);
}

} // namespace spark3d::document
