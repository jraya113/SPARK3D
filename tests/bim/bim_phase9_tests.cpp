#include <gtest/gtest.h>

#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sheet_annotations.hpp"

#include <filesystem>

using namespace spark3d::bim;

TEST(Phase9Tests, SheetAnnotationsRoundTripAndSvgInjection) {
    SheetAnnotationStore store;
    store.AddNote({"NOTE_1", "A101", 200.0, 180.0, "Verify firestop", "#b91c1c", 12.0, true, 160.0, 140.0});
    store.AddNote({"NOTE_2", "A201", 100.0, 100.0, "Other sheet", "#0f172a", 11.0, false, 0.0, 0.0});
    store.SetTagOffset("A101", "D1", 12.5, -8.0);

    const auto tmp = std::filesystem::temp_directory_path() / "spark3d_test.sparkann.json";
    ASSERT_TRUE(store.SaveFile(tmp).ok);
    const auto loaded = SheetAnnotationStore::LoadFile(tmp);
    ASSERT_TRUE(loaded.ok) << loaded.error;
    std::filesystem::remove(tmp);

    EXPECT_EQ(loaded.value.NotesForSheet("A101").size(), 1u);
    const auto off = loaded.value.GetTagOffset("A101", "D1");
    ASSERT_TRUE(off.has_value());
    EXPECT_DOUBLE_EQ(off->offsetX, 12.5);
    EXPECT_DOUBLE_EQ(off->offsetY, -8.0);

    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto plan = Drawing2DGenerator::GenerateFloorPlanSvg(doc, "LVL_1");
    ASSERT_TRUE(plan.ok);
    const auto annotated = loaded.value.ApplyToSvg(plan.value, "A101");
    EXPECT_NE(annotated.find("id=\"user-annotations\""), std::string::npos);
    EXPECT_NE(annotated.find("Verify firestop"), std::string::npos);
    EXPECT_EQ(annotated.find("Other sheet"), std::string::npos);
    EXPECT_TRUE(loaded.value.AllNotes().size() == 2u);
}

TEST(Phase9Tests, SheetAnnotationsRemoveNote) {
    SheetAnnotationStore store;
    store.AddNote({"N1", "A101", 50.0, 50.0, "Temp note"});
    EXPECT_TRUE(store.RemoveNote("N1"));
    EXPECT_FALSE(store.RemoveNote("N1"));
    EXPECT_TRUE(store.AllNotes().empty());
}
