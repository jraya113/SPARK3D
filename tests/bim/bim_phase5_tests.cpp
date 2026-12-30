#include <gtest/gtest.h>

#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/worksharing_sync.hpp"

#include <filesystem>

using namespace spark3d::bim;

TEST(Phase5Tests, OpLogJsonlRoundTripAndIncrementalReplay) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    WorksharingOpLog log;

    IfcElement newWall;
    newWall.globalId = "WALL_SYNC_1";
    newWall.name = "Synced Partition";
    newWall.type = IfcElementType::Wall;
    newWall.discipline = IfcDiscipline::Architecture;
    newWall.levelGlobalId = "LVL_1";
    newWall.materialName = "Gypsum Drywall";
    newWall.bounds = {{2.0, 2.0, 0.0}, {6.0, 2.2, 3.0}};

    log.Append({0, "2026-12-29T17:50:00Z", "alice", "WS_ARCH", WorksharingOpKind::AddElement, "WALL_SYNC_1", "Add partition", newWall});
    log.Append({0, "2026-12-29T17:51:00Z", "bob", "WS_ARCH", WorksharingOpKind::DeleteElement, "WALL_SYNC_1", "Remove partition", std::nullopt});

    const auto tmpPath = std::filesystem::temp_directory_path() / "spark3d_test.sparklog.jsonl";
    ASSERT_TRUE(log.SaveJsonl(tmpPath).ok);

    const auto loaded = WorksharingOpLog::LoadJsonl(tmpPath);
    ASSERT_TRUE(loaded.ok) << loaded.error;
    ASSERT_EQ(loaded.value.Size(), 2u);
    std::filesystem::remove(tmpPath);

    // Replay only seq 1 -> element should exist
    EXPECT_EQ(loaded.value.ReplayOnto(doc, nullptr, 0), 2u);
    EXPECT_FALSE(doc.FindElement("WALL_SYNC_1").has_value());

    // Replay from fresh doc after loading only op 1
    auto doc2 = BimViewerSession::BuildDemoOfficeBuilding();
    doc2.AddElement(newWall);
    EXPECT_EQ(loaded.value.ReplayOnto(doc2, nullptr, 1), 1u);
    EXPECT_FALSE(doc2.FindElement("WALL_SYNC_1").has_value());
}

TEST(Phase5Tests, ThreeWayMergeCleanNonConflictingChanges) {
    const auto base = BimViewerSession::BuildDemoOfficeBuilding();
    auto ours = base;
    auto theirs = base;

    ASSERT_TRUE(BimAuthoring::AddWallBetween(
        ours, "WALL_OURS", "Our Wall", "LVL_1",
        {1.0, 1.0, 0.0}, {4.0, 1.0, 0.0}, 0.2, 3.0, "Concrete").ok);
    ASSERT_TRUE(BimAuthoring::AddWallBetween(
        theirs, "WALL_THEIRS", "Their Wall", "LVL_1",
        {1.0, 5.0, 0.0}, {4.0, 5.0, 0.0}, 0.2, 3.0, "Brick").ok);

    const auto merged = WorksharingMerger::ThreeWayMerge(base, ours, theirs);
    EXPECT_FALSE(merged.HasConflicts());
    EXPECT_EQ(merged.addedFromOurs, 1u);
    EXPECT_EQ(merged.addedFromTheirs, 1u);
    EXPECT_TRUE(merged.mergedDocument.FindElement("WALL_OURS").has_value());
    EXPECT_TRUE(merged.mergedDocument.FindElement("WALL_THEIRS").has_value());
}

TEST(Phase5Tests, ThreeWayMergeDetectsAndResolvesConflicts) {
    const auto base = BimViewerSession::BuildDemoOfficeBuilding();
    auto ours = base;
    auto theirs = base;

    // Both modify WALL_S differently
    auto wsOurs = ours.FindElement("WALL_S");
    ASSERT_TRUE(wsOurs.has_value());
    wsOurs->materialName = "Brick Masonry";
    ours.RemoveElement("WALL_S");
    ours.AddElement(*wsOurs);

    auto wsTheirs = theirs.FindElement("WALL_S");
    ASSERT_TRUE(wsTheirs.has_value());
    wsTheirs->materialName = "Cast-in-Place Concrete";
    theirs.RemoveElement("WALL_S");
    theirs.AddElement(*wsTheirs);

    auto merged = WorksharingMerger::ThreeWayMerge(base, ours, theirs);
    ASSERT_TRUE(merged.HasConflicts());
    ASSERT_EQ(merged.conflicts.size(), 1u);
    EXPECT_EQ(merged.conflicts[0].elementId, "WALL_S");

    // Resolve by keeping both
    EXPECT_TRUE(WorksharingMerger::ResolveConflict(
        merged, "WALL_S", ConflictResolution::KeepBothRenameTheirs));
    EXPECT_FALSE(merged.HasConflicts());
    ASSERT_TRUE(merged.mergedDocument.FindElement("WALL_S").has_value());
    EXPECT_EQ(merged.mergedDocument.FindElement("WALL_S")->materialName, "Brick Masonry");
    ASSERT_TRUE(merged.mergedDocument.FindElement("WALL_S_REMOTE").has_value());
    EXPECT_EQ(merged.mergedDocument.FindElement("WALL_S_REMOTE")->materialName, "Cast-in-Place Concrete");
}
