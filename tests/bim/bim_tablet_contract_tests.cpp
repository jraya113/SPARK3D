#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

using namespace spark3d::bim;

TEST(BimTabletContractTest, IsolateLevelAndRestoreAllWorksCleanly) {
    BimViewerSession session;
    // Isolate Level 2
    for (const auto& lvl : session.Document().Levels()) {
        session.SetLevelVisible(lvl.globalId, lvl.globalId == "LVL_2");
    }
    const auto lvl2Scene = session.BuildRenderScene();
    ASSERT_FALSE(lvl2Scene.nodes.empty());
    for (const auto& n : lvl2Scene.nodes) {
        EXPECT_EQ(n.levelGlobalId, "LVL_2");
    }
    EXPECT_EQ(lvl2Scene.clashHighlightedCount, 0u); // L1 clash hidden when L2 isolated

    // Restore all levels
    for (const auto& lvl : session.Document().Levels()) {
        session.SetLevelVisible(lvl.globalId, true);
    }
    const auto full = session.BuildRenderScene();
    EXPECT_EQ(full.clashHighlightedCount, 2u); // BEAM_1 <-> DUCT_1 visible again
}

TEST(BimTabletContractTest, SectionBoxZSliderAndTouchWalkthroughUpdateState) {
    BimViewerSession session;
    session.ResetSectionBoxToProjectBounds();
    auto box = session.SectionBox();
    box.enabled = true;
    box.bounds.max.z = 3.0;
    session.SetSectionBox(box);
    const auto sliced = session.BuildRenderScene();
    EXPECT_LE(sliced.bounds.max.z, 3.0 + 1e-6);

    session.Camera().JumpToLevel(0.0, 2.0, 2.0);
    session.Camera().Turn(-45.0, 0.0); // yaw -> 0 (+X)
    session.Camera().MoveForward(0.8);
    EXPECT_NEAR(session.Camera().Position().x, 2.8, 1e-6);
    EXPECT_NEAR(session.Camera().Position().z, WalkthroughCamera::kDefaultEyeHeightMeters, 1e-6);
}

TEST(BimTabletContractTest, TabletQuickActionsAutoFixAndAuditParity) {
    BimViewerSession session;
    const auto clashesBefore = session.Document().DetectClashes(true, 0.0);
    ASSERT_FALSE(clashesBefore.empty());
    session.PushUndoSnapshot();
    ASSERT_TRUE(session.Document().AutoFixClash(clashesBefore.front().id, 0.05));
    EXPECT_LT(session.Document().DetectClashes(true, 0.0).size(), clashesBefore.size());
    EXPECT_TRUE(session.Undo());
    EXPECT_EQ(session.Document().DetectClashes(true, 0.0).size(), clashesBefore.size());
}
