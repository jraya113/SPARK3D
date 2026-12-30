#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

using namespace spark3d::bim;

TEST(BimDrawingTest, GeneratesFloorPlanSvgWithGridsWallsRoomsAndClashHighlight) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    Drawing2DOptions options;
    EXPECT_EQ(Drawing2DGenerator::GenerateFloorPlanSvg(doc, "LVL_1", options).value.find("#fca5a5"), std::string::npos);
    options.showClashes = true;
    const auto res = Drawing2DGenerator::GenerateFloorPlanSvg(doc, "LVL_1", options);
    ASSERT_TRUE(res.ok);
    EXPECT_NE(res.value.find("<svg"), std::string::npos);
    EXPECT_NE(res.value.find("FLOOR PLAN"), std::string::npos);
    EXPECT_NE(res.value.find("WALL_S"), std::string::npos);
    EXPECT_NE(res.value.find("DOOR_1"), std::string::npos);
    EXPECT_NE(res.value.find("Main Lobby"), std::string::npos);
    EXPECT_NE(res.value.find("DUCT_1"), std::string::npos);
    EXPECT_NE(res.value.find("#fca5a5"), std::string::npos); // Clash highlight fill

    const auto out = std::filesystem::temp_directory_path() / "spark3d_bim_plan.svg";
    ASSERT_TRUE(Drawing2DGenerator::WriteSvgFile(res.value, out).ok);
    std::filesystem::remove(out);
}

TEST(BimDrawingTest, GeneratesSectionSvgWithLevelDatumLinesAndSlabs) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto res = Drawing2DGenerator::GenerateSectionSvg(doc, 'Y', 6.0);
    ASSERT_TRUE(res.ok);
    EXPECT_NE(res.value.find("SECTION Y"), std::string::npos);
    EXPECT_NE(res.value.find("Level 1 (Ground)"), std::string::npos);
    EXPECT_NE(res.value.find("Level 2"), std::string::npos);
    EXPECT_NE(res.value.find("SLAB_1"), std::string::npos);
    EXPECT_NE(res.value.find("BEAM_1"), std::string::npos);
}
