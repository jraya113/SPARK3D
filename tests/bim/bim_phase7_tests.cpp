#include <gtest/gtest.h>

#include "spark3d/bim/advanced_geometry.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/spatial_index.hpp"

#include <iostream>

using namespace spark3d::bim;

TEST(Phase7Tests, BvhSpatialIndexQueryRaycastAndClashBroadphase) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    BimSpatialIndex bvh;
    bvh.Build(doc);
    EXPECT_FALSE(bvh.Empty());
    EXPECT_EQ(bvh.ElementCount(), doc.Elements().size());
    EXPECT_GT(bvh.NodeCount(), 1u);

    // Region query covering entire building should return all elements
    const auto allHits = bvh.QueryAabb({{-5.0, -5.0, -5.0}, {30.0, 30.0, 30.0}});
    EXPECT_EQ(allHits.size(), doc.Elements().size());

    // Raycast shooting straight into the demo building must hit something
    const auto hit = bvh.Raycast({-5.0, 4.0, 1.5}, {1.0, 0.0, 0.0}, 100.0);
    ASSERT_TRUE(hit.has_value());
    EXPECT_GT(hit->distance, 0.0);

    // Broadphase clash pairs must find overlapping beam/duct candidates
    const auto pairs = bvh.FindCandidateClashPairs(0.0, true);
    EXPECT_FALSE(pairs.empty());
}

TEST(Phase7Tests, BvhScaleBenchmark50kElements) {
    const auto res = BimSpatialIndex::RunScaleBenchmark(50000);
    EXPECT_EQ(res.elementCount, 50000u);
    EXPECT_LT(res.bvhBuildMs, 2000.0);
    EXPECT_LT(res.raycast1000Ms, 500.0);
    std::cout << "[BENCH 50k] BVH build=" << res.bvhBuildMs << " ms"
              << ", AABB query=" << res.aabbQueryMs << " ms"
              << ", 1000 raycasts=" << res.raycast1000Ms << " ms"
              << ", broadphase clash=" << res.broadphaseClashMs << " ms"
              << " (" << res.broadphasePairCount << " pairs)\n";
}

TEST(Phase7Tests, AngledCurvedAndCurtainWallGeometry) {
    const auto angled = AdvancedGeometryBuilder::BuildAngledWallMesh(
        "WALL_ANG_1", "Diagonal Feature Wall", {0.0, 0.0, 0.0}, {6.0, 6.0, 0.0}, 0.25, 3.2);
    EXPECT_EQ(angled.vertices.size(), 24u); // 6 faces * 4 verts
    EXPECT_EQ(angled.indices.size(), 36u);  // 12 triangles

    const auto curved = AdvancedGeometryBuilder::BuildCurvedWallMesh(
        "WALL_ARC_1", "Curved Atrium Wall", {0.0, 0.0, 0.0}, 5.0, 0.0, 90.0, 0.25, 3.5, 16);
    EXPECT_GT(curved.vertices.size(), 200u);
    EXPECT_GT(curved.indices.size(), 300u);

    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto cwRes = AdvancedGeometryBuilder::AddCurtainWallGrid(
        doc, "CW_FRONT", "LVL_1", {0.0, 0.0, 0.0}, {12.0, 0.0, 0.0}, 3.6, 4, 2);
    ASSERT_TRUE(cwRes.ok) << cwRes.error;
    EXPECT_EQ(cwRes.value.mullionCount, 5u);
    EXPECT_EQ(cwRes.value.transomCount, 3u);
    EXPECT_EQ(cwRes.value.glazingPanelCount, 8u);
    EXPECT_EQ(cwRes.value.createdElementIds.size(), 16u);
}
