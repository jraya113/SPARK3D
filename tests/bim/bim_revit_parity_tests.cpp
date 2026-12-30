#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sheet_composer.hpp"

#include <gtest/gtest.h>

namespace spark3d::bim {
namespace {

TEST(BimRevitParityTest, FamilyTypePropagationCostAndStepRoundTrip) {
    IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    ASSERT_GE(doc.FamilyTypes().size(), 10u);

    // Update beam family type material and cost — must propagate to BEAM_1 and BEAM_2
    auto beamType = doc.FindFamilyType("BM-W14X22");
    ASSERT_TRUE(beamType.has_value());
    beamType->materialName = "Steel A572 Gr50";
    beamType->fireRating = "3HR";
    beamType->unitCostPerM3 = 5000.0;
    EXPECT_TRUE(doc.UpdateFamilyType(*beamType, true));

    const auto b1 = doc.FindElement("BEAM_1");
    const auto b2 = doc.FindElement("BEAM_2");
    ASSERT_TRUE(b1.has_value());
    ASSERT_TRUE(b2.has_value());
    EXPECT_EQ(b1->materialName, "Steel A572 Gr50");
    EXPECT_EQ(b2->materialName, "Steel A572 Gr50");
    EXPECT_EQ(b1->properties.at("FireRating"), "3HR");

    // Verify QTO schedule computes non-zero estimated cost
    double totalCost = 0.0;
    for (const auto& r : doc.BuildSchedule()) {
        totalCost += r.estimatedCost;
    }
    EXPECT_GT(totalCost, 10000.0);

    // Round-trip through IFC4 STEP text preserves family types, TYPE tags, and PHASE tags
    const auto step = doc.SerializeIfc4();
    ASSERT_TRUE(step.ok);
    EXPECT_NE(step.value.find("IFCTYPEPRODUCT"), std::string::npos);

    const auto parsed = IfcDocument::ParseIfc4(step.value);
    ASSERT_TRUE(parsed.ok);
    EXPECT_EQ(parsed.value.FamilyTypes().size(), doc.FamilyTypes().size());
    const auto parsedSlab1 = parsed.value.FindElement("SLAB_1");
    ASSERT_TRUE(parsedSlab1.has_value());
    EXPECT_EQ(parsedSlab1->familyTypeId, "SL-C30");
    EXPECT_EQ(parsedSlab1->phase, BimPhase::Existing);
}

TEST(BimRevitParityTest, PhaseFilterAndVgCategoryOverridesControlScene) {
    BimViewerSession session;
    const auto allScene = session.BuildRenderScene();

    session.SetPhaseFilter(PhaseFilter::ShowExistingOnly);
    const auto existingScene = session.BuildRenderScene();
    EXPECT_GT(existingScene.nodes.size(), 0u);
    EXPECT_LT(existingScene.nodes.size(), allScene.nodes.size());

    session.SetPhaseFilter(PhaseFilter::ShowAll);
    session.SetCategoryVisible(IfcElementType::Window, false);
    const auto noWindows = session.BuildRenderScene();
    EXPECT_LT(noWindows.nodes.size(), allScene.nodes.size());
    for (const auto& n : noWindows.nodes) {
        EXPECT_NE(n.type, IfcElementType::Window);
    }
}

TEST(BimRevitParityTest, StairGeneratesSteppedTreadsAndAuthoringHelpersWork) {
    IfcDocument doc("Stair Test");
    doc.AddLevel({"L1", "Level 1", 0.0});
    doc.AddLevel({"L2", "Level 2", 3.6});
    ASSERT_TRUE(BimAuthoring::AddStair(doc, "S1", "Main Stair", "L1", "L2", 1.0, 1.0, 1.4, 4.2, 12).ok);
    ASSERT_TRUE(BimAuthoring::AddFooting(doc, "F1", "Pad", "L1", 0.0, 0.0).ok);
    ASSERT_TRUE(BimAuthoring::AddRoof(doc, "R1", "Roof", "L2", 0.0, 0.0, 10.0, 10.0).ok);

    BimViewerSession session(doc);
    const auto scene = session.BuildRenderScene();
    bool foundStair = false;
    for (const auto& n : scene.nodes) {
        if (n.globalId == "S1") {
            foundStair = true;
            // 12 stepped treads + 2x6 sloped steel stringer segments = 288 triangles
            EXPECT_EQ(n.indices.size() / 3, 288u);
        }
    }
    EXPECT_TRUE(foundStair);
}

TEST(BimRevitParityTest, GeneratesElevationsAndComposedSheetA101) {
    const IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto south = Drawing2DGenerator::GenerateElevationSvg(doc, ElevationDirection::South);
    ASSERT_TRUE(south.ok);
    EXPECT_NE(south.value.find("South Elevation"), std::string::npos);
    EXPECT_NE(south.value.find("WIN_L2_S"), std::string::npos);

    const auto north = Drawing2DGenerator::GenerateElevationSvg(doc, ElevationDirection::North);
    ASSERT_TRUE(north.ok);
    const auto east = Drawing2DGenerator::GenerateElevationSvg(doc, ElevationDirection::East);
    ASSERT_TRUE(east.ok);
    const auto west = Drawing2DGenerator::GenerateElevationSvg(doc, ElevationDirection::West);
    ASSERT_TRUE(west.ok);

    const DrawingSheet a101 = SheetComposer::BuildDefaultA101Sheet(doc);
    const auto sheetSvg = SheetComposer::ComposeSheetSvg(doc, a101);
    ASSERT_TRUE(sheetSvg.ok);
    EXPECT_NE(sheetSvg.value.find("A101"), std::string::npos);
    EXPECT_NE(sheetSvg.value.find("NORTH"), std::string::npos);
    EXPECT_NE(sheetSvg.value.find("REVISIONS"), std::string::npos);
    EXPECT_NE(sheetSvg.value.find("Level 1 Floor Plan"), std::string::npos);
    EXPECT_NE(sheetSvg.value.find("South Elevation"), std::string::npos);
    EXPECT_NE(sheetSvg.value.find("Building Section A-A"), std::string::npos);

    const auto s101 = SheetComposer::ComposeSheetSvg(doc, SheetComposer::BuildDefaultS101Sheet(doc));
    ASSERT_TRUE(s101.ok);
    EXPECT_NE(s101.value.find("S101"), std::string::npos);
    EXPECT_NE(s101.value.find("East Structural Elevation"), std::string::npos);

    const auto m101 = SheetComposer::ComposeSheetSvg(doc, SheetComposer::BuildDefaultM101Sheet(doc));
    ASSERT_TRUE(m101.ok);
    EXPECT_NE(m101.value.find("M101"), std::string::npos);
    EXPECT_NE(m101.value.find("Clash Coordination Section"), std::string::npos);
}

TEST(BimRevitParityTest, LevelAndGridCrudOperationsWork) {
    IfcDocument doc("Levels Grids Test");
    doc.AddLevel({"L1", "Level 1", 0.0});
    EXPECT_TRUE(doc.UpdateLevel({"L1", "Ground Floor", 0.2}));
    EXPECT_EQ(doc.FindLevel("L1")->name, "Ground Floor");
    EXPECT_TRUE(doc.RemoveLevel("L1"));
    EXPECT_FALSE(doc.FindLevel("L1").has_value());

    doc.AddGridLine({"A", {0, 0, 0}, {0, 10, 0}});
    ASSERT_EQ(doc.GridLines().size(), 1u);
    EXPECT_TRUE(doc.RemoveGridLine("A"));
    EXPECT_TRUE(doc.GridLines().empty());
}

TEST(BimRevitParityTest, GableHouseTemplateAndBcf21XmlExportWork) {
    const IfcDocument house = BimViewerSession::BuildGableHouseTemplate();
    BimViewerSession s(house);
    const auto scene = s.BuildRenderScene();
    bool foundGable = false;
    for (const auto& n : scene.nodes) {
        if (n.globalId == "ROOF_GABLE") {
            foundGable = true;
            EXPECT_EQ(n.indices.size() / 3, 8u); // 2 slopes + 2 gables + 2 soffit tris
        }
    }
    EXPECT_TRUE(foundGable);

    const IfcDocument office = BimViewerSession::BuildDemoOfficeBuilding();
    const auto topics = office.BuildBcfTopicsFromClashes(office.DetectClashes(true, 0.0));
    const auto xml = IfcDocument::SerializeBcf21Xml(topics);
    ASSERT_TRUE(xml.ok);
    EXPECT_NE(xml.value.find("<Markup"), std::string::npos);
    EXPECT_NE(xml.value.find("version=\"2.1\""), std::string::npos);
    EXPECT_NE(xml.value.find("IfcGuid=\"BEAM_1\""), std::string::npos);
    EXPECT_NE(xml.value.find("IfcGuid=\"DUCT_1\""), std::string::npos);
}

} // namespace
} // namespace spark3d::bim
