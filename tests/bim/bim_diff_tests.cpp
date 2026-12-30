#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/model_diff.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

namespace spark3d::bim {
namespace {

TEST(BimDiffTest, DetectsAddedRemovedAndModifiedElements) {
    const IfcDocument base = BimViewerSession::BuildDemoOfficeBuilding();
    IfcDocument rev = base;

    // 1. Add a new wall
    ASSERT_TRUE(BimAuthoring::AddWallBetween(rev, "WALL_REV_1", "Added Partition", "LVL_1",
                                             {2.0, 4.0, 0.0}, {8.0, 4.0, 0.0}, 0.2, 3.0).ok);
    // 2. Remove PIPE_1
    EXPECT_TRUE(rev.RemoveElement("PIPE_1"));
    // 3. Modify BEAM_1 material & phase
    auto b1 = rev.FindElement("BEAM_1");
    ASSERT_TRUE(b1.has_value());
    b1->materialName = "Steel A572";
    b1->phase = BimPhase::Demolished;
    EXPECT_TRUE(rev.UpdateElement(*b1));

    const auto diff = BimModelDiff::Compare(base, rev);
    EXPECT_TRUE(diff.HasChanges());
    EXPECT_EQ(diff.addedCount, 1u);
    EXPECT_EQ(diff.removedCount, 1u);
    EXPECT_EQ(diff.modifiedCount, 1u);

    const std::string text = BimModelDiff::FormatReportText(diff);
    EXPECT_NE(text.find("WALL_REV_1"), std::string::npos);
    EXPECT_NE(text.find("PIPE_1"), std::string::npos);
    EXPECT_NE(text.find("material"), std::string::npos);
    EXPECT_NE(text.find("phase"), std::string::npos);
}

TEST(BimDiffTest, IdenticalModelsHaveZeroDifferences) {
    const IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto diff = BimModelDiff::Compare(doc, doc);
    EXPECT_FALSE(diff.HasChanges());
    EXPECT_DOUBLE_EQ(diff.deltaTotalVolumeM3, 0.0);
}

TEST(BimDiffTest, ComputesEnvelopeWwrAndSlabDeadLoad) {
    const IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto env = BimEngineeringTools::ComputeEnvelopeMetrics(doc);
    EXPECT_GT(env.grossWallAreaM2, 50.0);
    EXPECT_GT(env.grossWindowAreaM2, 10.0);
    EXPECT_GT(env.windowToWallRatioPct, 0.0);
    EXPECT_GT(env.slabDeadLoadKN, 100.0); // Concrete 24 kN/m3 * 72 m3 ~ 1728 kN
}

} // namespace
} // namespace spark3d::bim
