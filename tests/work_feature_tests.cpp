// Work planes, axes and points that are made from faces, edges and points.
#include "spark3d/document/datums.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d::document;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::Plane3;
using spark3d::kernel::Vec3;

constexpr double kClose = 1.0e-6;

class WorkFeatureTest : public ::testing::Test {
protected:
    static FeatureNode Feature(FeatureType type, std::map<std::string, double> parameters = {}) {
        FeatureNode f;
        f.type = type;
        f.parameters = std::move(parameters);
        return f;
    }
    static FeatureNode Plane(WorkPlaneKind kind) { return Feature(FeatureType::WorkPlane, {{param::kKind, static_cast<double>(kind)}}); }
    static FeatureNode Axis(WorkAxisKind kind) { return Feature(FeatureType::WorkAxis, {{param::kKind, static_cast<double>(kind)}}); }
    static FeatureNode Point(WorkPointKind kind) { return Feature(FeatureType::WorkPoint, {{param::kKind, static_cast<double>(kind)}}); }

    std::string Add(const FeatureNode& f) {
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.ok ? session.ListFeatures().back().id : std::string();
    }
    void ExpectRefused(const FeatureNode& f, const std::string& reason) {
        const auto result = session.AddFeature(f);
        EXPECT_FALSE(result.ok);
        EXPECT_NE(result.error.find(reason), std::string::npos) << result.error;
    }

    /// Where the 3D view shows it.
    Plane3 PlaceOf(const std::string& id) const {
        for (const auto& datum : ListDatums(session)) {
            if (datum.id == id) {
                return datum.place;
            }
        }
        ADD_FAILURE() << "not listed: " << id;
        return {};
    }
    std::string Point(double x, double y, double z) {
        return Add(Feature(FeatureType::WorkPoint, {{param::kDx, x}, {param::kDy, y}, {param::kDz, z}}));
    }

    std::string AddBody(const FeatureNode& f) {
        Add(f);
        return session.ListBodies().back().id;
    }
    std::string AddBox() { return AddBody(Feature(FeatureType::Box, {{"dx", 40.0}, {"dy", 30.0}, {"dz", 20.0}})); }
    std::string AddCylinder() { return AddBody(Feature(FeatureType::Cylinder, {{"radius", 10.0}, {"height", 50.0}})); }

    std::string Face(const std::string& body, const Vec3& normal) const {
        for (const auto& f : session.ListFaces(body)) {
            const Vec3& n = f.info.normal;
            if (f.info.surfaceType == FaceSurfaceType::Plane && n.x * normal.x + n.y * normal.y + n.z * normal.z > 0.999) {
                return f.id;
            }
        }
        ADD_FAILURE() << "no such face";
        return {};
    }
    std::string RoundFace(const std::string& body) const {
        for (const auto& f : session.ListFaces(body)) {
            if (f.info.surfaceType == FaceSurfaceType::Cylinder) {
                return f.id;
            }
        }
        ADD_FAILURE() << "no round face";
        return {};
    }
    std::string Edge(const std::string& body, const Vec3& middle) const {
        for (const auto& e : session.ListEdges(body)) {
            const Vec3& m = e.info.midpoint;
            if (std::abs(m.x - middle.x) + std::abs(m.y - middle.y) + std::abs(m.z - middle.z) < 1.0e-3) {
                return e.id;
            }
        }
        ADD_FAILURE() << "no such edge";
        return {};
    }

    static void ExpectAt(const Vec3& p, double x, double y, double z) {
        EXPECT_NEAR(p.x, x, kClose);
        EXPECT_NEAR(p.y, y, kClose);
        EXPECT_NEAR(p.z, z, kClose);
    }
    static double Distance(const Plane3& plane, const Vec3& p) {
        const Vec3& o = plane.origin;
        const Vec3& n = plane.normal;
        return (p.x - o.x) * n.x + (p.y - o.y) * n.y + (p.z - o.z) * n.z;
    }

    DocumentSession session;
};

TEST_F(WorkFeatureTest, APlaneTurnsAroundAnEdge) {
    const auto box = AddBox();
    auto plane = Plane(WorkPlaneKind::Angle);
    plane.targetBodyId = box;
    plane.targetEdgeIds = {Edge(box, {20, 0, 20})};
    plane.parameters[param::kPlane] = 2.0;
    plane.parameters[param::kAngleDeg] = 30.0;
    const Plane3 place = PlaceOf(Add(plane));
    EXPECT_NEAR(place.normal.z, std::cos(std::numbers::pi / 6.0), kClose);
    EXPECT_NEAR(std::abs(place.normal.y), 0.5, kClose);
    EXPECT_NEAR(Distance(place, {0, 0, 20}), 0.0, kClose);
    EXPECT_NEAR(Distance(place, {40, 0, 20}), 0.0, kClose);

    plane.targetEdgeIds = {Edge(box, {0, 0, 10})}; // It stands on the plane.
    ExpectRefused(plane, "runs along the plane");
}

TEST_F(WorkFeatureTest, APlaneLiesMidwayBetweenFaces) {
    const auto box = AddBox();
    auto plane = Plane(WorkPlaneKind::Midway);
    plane.targetBodyId = plane.toolBodyId = box;
    plane.targetFaceId = Face(box, {1, 0, 0});
    plane.toolFaceId = Face(box, {-1, 0, 0});
    const Plane3 middle = PlaceOf(Add(plane));
    EXPECT_NEAR(std::abs(middle.normal.x), 1.0, kClose);
    EXPECT_NEAR(middle.origin.x, 20.0, kClose);

    plane.toolFaceId = Face(box, {0, 1, 0}); // Halves the corner at x 40, y 30
    const Plane3 half = PlaceOf(Add(plane));
    EXPECT_NEAR(Distance(half, {40, 30, 0}), 0.0, kClose);
    EXPECT_NEAR(Distance(half, {30, 20, 5}), 0.0, kClose);
}

TEST_F(WorkFeatureTest, APlaneGoesThroughPoints) {
    auto plane = Plane(WorkPlaneKind::ThreePoints);
    plane.referenceFeatureIds = {Point(10, 0, 0), Point(0, 10, 0), Point(0, 0, 10)};
    const Plane3 place = PlaceOf(Add(plane));
    EXPECT_NEAR(std::abs(place.normal.x), 1.0 / std::sqrt(3.0), kClose);
    EXPECT_NEAR(Distance(place, {0, 0, 10}), 0.0, kClose);

    plane.referenceFeatureIds = {"origin/center", plane.referenceFeatureIds[0], Point(20, 0, 0)};
    ExpectRefused(plane, "on one line");
    plane.referenceFeatureIds.pop_back();
    ExpectRefused(plane, "three points");
}

TEST_F(WorkFeatureTest, APlaneGoesThroughTwoEdges) {
    const auto box = AddBox();
    auto plane = Plane(WorkPlaneKind::TwoEdges);
    plane.targetBodyId = box;
    plane.targetEdgeIds = {Edge(box, {0, 0, 10}), Edge(box, {40, 30, 10})}; // Across the box
    const Plane3 place = PlaceOf(Add(plane));
    EXPECT_NEAR(place.normal.z, 0.0, kClose);
    EXPECT_NEAR(Distance(place, {20, 15, 0}), 0.0, kClose);
    plane.targetEdgeIds = {Edge(box, {0, 0, 10}), Edge(box, {20, 30, 20})};
    ExpectRefused(plane, "No plane goes through both edges");
}

TEST_F(WorkFeatureTest, APlaneTouchesARoundFace) {
    const auto rod = AddCylinder();
    auto plane = Plane(WorkPlaneKind::Tangent);
    plane.targetBodyId = rod;
    plane.targetFaceId = RoundFace(rod);
    plane.parameters[param::kPlane] = 0.0;
    const auto id = Add(plane);
    ExpectAt(PlaceOf(id).normal, 1, 0, 0);
    ExpectAt(PlaceOf(id).origin, 10, 0, 25);
    plane.parameters[param::kAngleDeg] = 180.0;
    ExpectAt(PlaceOf(Add(plane)).origin, -10, 0, 25);
    plane.parameters[param::kPlane] = 2.0; // The axis runs through it.
    ExpectRefused(plane, "right angle");

    // The rod may become thicker later. The plane was made before that.
    auto thicker = Feature(FeatureType::PushPullFace, {{"offset", 5.0}});
    thicker.targetBodyId = rod;
    thicker.targetFaceId = plane.targetFaceId;
    Add(thicker);
    ExpectAt(PlaceOf(id).origin, 10, 0, 25);
    FeatureNode sketch;
    ASSERT_TRUE(PlaceOnDatum(sketch, session, id));
    EXPECT_NEAR(session.PlaneForSketch(sketch).value.origin.x, 10.0, kClose);
}

TEST_F(WorkFeatureTest, APlaneStandsAcrossAPath) {
    const auto box = AddBox();
    auto plane = Plane(WorkPlaneKind::AlongPath);
    plane.targetBodyId = box;
    plane.targetEdgeIds = {Edge(box, {20, 0, 20})};
    plane.parameters[param::kDistance] = 10.0;
    const Plane3 place = PlaceOf(Add(plane));
    EXPECT_NEAR(std::abs(place.normal.x), 1.0, kClose);
    EXPECT_NEAR(std::min(std::abs(place.origin.x - 10.0), std::abs(place.origin.x - 30.0)), 0.0, 1.0e-4);
    plane.parameters[param::kDistance] = 41.0;
    ExpectRefused(plane, "shorter");
}

TEST_F(WorkFeatureTest, AnAxisFollowsEdgesPointsAndPlanes) {
    const auto rod = AddCylinder();
    auto axis = Axis(WorkAxisKind::Edge);
    axis.targetBodyId = rod;
    for (const auto& edge : session.ListEdges(rod)) {
        if (edge.info.closed) {
            axis.targetEdgeIds = {edge.id};
        }
    }
    const Plane3 middle = PlaceOf(Add(axis));
    EXPECT_NEAR(std::abs(middle.normal.z), 1.0, kClose);
    EXPECT_NEAR(middle.origin.x, 0.0, kClose);

    const auto box = AddBox();
    axis.targetBodyId = box;
    axis.targetEdgeIds = {Edge(box, {40, 30, 10})};
    const auto corner = Add(axis);
    EXPECT_NEAR(PlaceOf(corner).origin.x, 40.0, kClose);

    axis = Axis(WorkAxisKind::TwoPoints);
    axis.referenceFeatureIds = {"origin/center", Point(3, 4, 0)};
    ExpectAt(PlaceOf(Add(axis)).normal, 0.6, 0.8, 0);
    axis.referenceFeatureIds[1] = "origin/center";
    ExpectRefused(axis, "same place");

    axis = Axis(WorkAxisKind::TwoPlanes);
    axis.targetBodyId = box;
    axis.targetFaceId = Face(box, {1, 0, 0});
    axis.parameters[param::kPlane] = 1.0;
    const Plane3 line = PlaceOf(Add(axis));
    EXPECT_NEAR(std::abs(line.normal.z), 1.0, kClose);
    EXPECT_NEAR(line.origin.x, 40.0, kClose);
    EXPECT_NEAR(line.origin.y, 0.0, kClose);
    axis.parameters[param::kPlane] = 0.0;
    ExpectRefused(axis, "parallel");

    // A pattern turns around it.
    auto pattern = Feature(FeatureType::PatternCircular, {{"count", 2.0}});
    pattern.targetBodyId = box;
    pattern.referenceFeatureId = corner;
    Add(pattern);
    EXPECT_NEAR(session.GetBodyBoundingBox(box).value.max.x, 80.0, 1.0e-3);
}

TEST_F(WorkFeatureTest, APointSitsOnEdgesAndPlanes) {
    const auto box = AddBox();
    auto point = Point(WorkPointKind::EdgesMeet);
    point.targetBodyId = box;
    point.targetEdgeIds = {Edge(box, {20, 0, 20}), Edge(box, {40, 15, 20})};
    ExpectAt(PlaceOf(Add(point)).origin, 40, 0, 20);
    point.targetEdgeIds = {Edge(box, {20, 0, 20}), Edge(box, {40, 30, 10})};
    ExpectRefused(point, "don't meet");

    point = Point(WorkPointKind::OnEdge);
    point.targetBodyId = box;
    point.targetEdgeIds = {Edge(box, {20, 0, 20})};
    ExpectAt(PlaceOf(Add(point)).origin, 20, 0, 20);

    point = Point(WorkPointKind::LineAndPlane);
    point.targetBodyId = box;
    point.targetEdgeIds = {Edge(box, {40, 30, 10})};
    point.parameters[param::kPlane] = 2.0;
    ExpectAt(PlaceOf(Add(point)).origin, 40, 30, 0);
    point.parameters[param::kPlane] = 0.0;
    ExpectRefused(point, "runs along the plane");

    point = Point(WorkPointKind::CircleCenter);
    point.targetBodyId = box;
    point.targetEdgeIds = {Edge(box, {40, 30, 10})};
    ExpectRefused(point, "round edge");
}

TEST_F(WorkFeatureTest, TheyMoveWithAnEarlierFeature) {
    const auto box = AddBox();
    auto point = Point(WorkPointKind::EdgesMeet);
    point.targetBodyId = box;
    point.targetEdgeIds = {Edge(box, {20, 0, 20}), Edge(box, {40, 15, 20})};
    const auto id = Add(point);
    auto larger = session.ListFeatures().front();
    larger.parameters["dx"] = 60.0;
    ASSERT_TRUE(session.UpdateFeature(larger).ok);
    ExpectAt(PlaceOf(id).origin, 60, 0, 20);

    ASSERT_TRUE(ShowDatums(session, {id}, false).ok);
    EXPECT_FALSE(IsDatumShown(session, id));
}

} // namespace
