#include <gtest/gtest.h>

#include "spark3d/bim/structural_detailing.hpp"

using namespace spark3d::bim;

TEST(DetailingTests, ColumnRebarCageGeneratesBarsStirrupsAndWeight) {
    const Aabb3 col{{0.0, 0.0, 0.0}, {0.40, 0.40, 3.60}};
    const auto cage = StructuralDetailer::BuildColumnRebarCage("REB_COL_1", col, 20.0, 10.0, 40.0, 200.0);
    EXPECT_EQ(cage.longitudinalBarCount, 4u);
    EXPECT_GE(cage.stirrupCount, 17u);
    EXPECT_GT(cage.totalLengthM, 25.0);
    EXPECT_GT(cage.estimatedWeightKg, 40.0);
    EXPECT_GT(cage.mesh.vertices.size(), 100u);
    EXPECT_GT(cage.mesh.indices.size(), 150u);
}

TEST(DetailingTests, BoltedGussetConnectionGeneratesPlateAndBoltArray) {
    const auto conn = StructuralDetailer::BuildBoltedGussetConnection(
        "CONN_1", {2.0, 0.0, 3.2}, 0.45, 0.45, 0.016, 2, 3, 20.0);
    EXPECT_EQ(conn.boltCount, 6u);
    EXPECT_GT(conn.estimatedShearCapacityKn, 300.0);
    EXPECT_EQ(conn.mesh.vertices.size(), (1u + 6u) * 24u); // 1 plate + 6 bolts
    EXPECT_EQ(conn.mesh.indices.size(), (1u + 6u) * 36u);
}
