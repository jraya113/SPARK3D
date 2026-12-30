#include <gtest/gtest.h>

#include "spark3d/bim/mep_routing.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/solid_primitives.hpp"

using namespace spark3d::bim;

TEST(Phase8Tests, MepRouterCreatesConnectedSegmentsAndElbows) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto res = MepRouter::RouteOrthogonal(
        doc, "HVAC_ROUTE_1", "LVL_1", IfcElementType::Duct,
        {1.0, 1.0, 2.8}, {9.0, 6.0, 2.8}, 0.28, 0.45);
    ASSERT_TRUE(res.ok) << res.error;
    EXPECT_GE(res.value.segmentIds.size(), 2u);
    EXPECT_GE(res.value.elbowCount, 1u);
    EXPECT_EQ(res.value.fittingIds.size(), res.value.elbowCount);
    EXPECT_GT(res.value.totalLengthM, 12.0);
    EXPECT_GT(res.value.estimatedPressureDropPa, 0.0);

    // Every generated segment and fitting exists in document
    for (const auto& id : res.value.segmentIds) {
        EXPECT_TRUE(doc.FindElement(id).has_value());
    }
    for (const auto& id : res.value.fittingIds) {
        EXPECT_TRUE(doc.FindElement(id).has_value());
    }
}

TEST(Phase8Tests, MepRouterPressureDropScalesWithLengthAndBends) {
    const double shortRun = MepRouter::EstimatePressureDropPa(5.0, 0, 0.30, true);
    const double longBentRun = MepRouter::EstimatePressureDropPa(20.0, 3, 0.30, true);
    EXPECT_GT(longBentRun, shortRun * 3.0);

    const double pipeLoss = MepRouter::EstimatePressureDropPa(10.0, 2, 0.08, false);
    EXPECT_GT(pipeLoss, 100.0);
}

TEST(Phase8Tests, SolidPrimitiveBuildersGenerateValidMeshes) {
    // 1. Extrusion (pentagon)
    const auto ext = SolidPrimitiveBuilder::ExtrudePolygon2D(
        "EXT_1", "Pentagon Column",
        {{0.0, 0.0}, {1.0, 0.0}, {1.3, 0.8}, {0.5, 1.4}, {-0.3, 0.8}},
        3.0, 0.0);
    EXPECT_EQ(ext.vertices.size(), 30u); // 5 side quads (20) + 2 caps (10)
    EXPECT_EQ(ext.indices.size(), 48u);  // 5*6 (30) + 2*3*3 (18)

    // 2. Revolve (bollard / column base)
    const auto rev = SolidPrimitiveBuilder::RevolveProfile(
        "REV_1", "Turned Bollard",
        {{0.18, 0.0}, {0.14, 0.6}, {0.09, 0.9}, {0.0, 1.0}},
        12, 360.0);
    EXPECT_EQ(rev.vertices.size(), 12u * 3u * 4u);
    EXPECT_EQ(rev.indices.size(), 12u * 3u * 6u);

    // 3. Sweep (3D handrail)
    const auto swp = SolidPrimitiveBuilder::SweepCircleAlongPath(
        "SWP_1", "Stair Handrail",
        {{0.0, 0.0, 0.9}, {2.0, 0.0, 1.8}, {4.0, 0.0, 2.7}},
        0.025, 10);
    EXPECT_EQ(swp.vertices.size(), 2u * 10u * 4u);
    EXPECT_EQ(swp.indices.size(), 2u * 10u * 6u);
}
