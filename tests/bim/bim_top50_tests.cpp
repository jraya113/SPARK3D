#include <gtest/gtest.h>

#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/code_compliance.hpp"
#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/gltf_exporter.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/mcp_server.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sheet_composer.hpp"

using namespace spark3d::bim;

TEST(Top50Tests, CodeComplianceAdaStairFireHeatSteelConcreteCarbonStorm) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    ASSERT_TRUE(BimAuthoring::AddRamp(doc, "RAMP_1", "Entry Ramp", "LVL_1", {0, 0, 0}, 6.0, 1.5, 0.45).ok);

    const auto ada = BimCodeCompliance::CheckAdaCompliance(doc);
    ASSERT_GE(ada.size(), 2u);

    const auto stairs = BimCodeCompliance::CheckStairCodeIbc(doc);
    ASSERT_FALSE(stairs.empty());

    const auto fire = BimCodeCompliance::CheckFireRatingContinuity(doc);
    ASSERT_FALSE(fire.empty());

    const auto heat = BimCodeCompliance::ComputeGlazingHeatLoad(doc);
    EXPECT_GT(heat.totalWatts, 0.0);

    const auto steel = BimCodeCompliance::ComputeSteelTonnage(doc);
    ASSERT_FALSE(steel.empty());
    EXPECT_GT(steel.front().metricTons, 0.0);

    const auto pour = BimCodeCompliance::ComputeConcretePourByLevel(doc);
    ASSERT_FALSE(pour.empty());
    EXPECT_GE(pour.front().truckloads10Yd3, 1);

    const auto carb = BimCodeCompliance::CompareCarbonReduction(doc, 30.0, 25.0);
    EXPECT_GT(carb.savedKgCO2e, 0.0);
    EXPECT_GT(carb.reductionPct, 0.0);

    const auto storm = BimCodeCompliance::EstimateRoofStormwaterRunoff(doc);
    EXPECT_GT(storm.peakFlowLps, 0.0);
}

TEST(Top50Tests, AuthoringOffsetSplitRampAndBayGrid) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    ASSERT_TRUE(BimAuthoring::OffsetWall(doc, "WALL_S", "WALL_S_OFF", 2.0).ok);
    EXPECT_TRUE(doc.FindElement("WALL_S_OFF").has_value());

    const auto split = BimAuthoring::SplitWallMidpoint(doc, "WALL_S");
    ASSERT_TRUE(split.ok) << split.error;
    EXPECT_TRUE(doc.FindElement(split.value.first).has_value());
    EXPECT_TRUE(doc.FindElement(split.value.second).has_value());

    const auto bay = BimAuthoring::GenerateBayGrid(doc, 2, 2, 6.0, 6.0, 2);
    ASSERT_TRUE(bay.ok) << bay.error;
    EXPECT_GT(bay.value, 20);
}

TEST(Top50Tests, Ifc4ValidatorAndUnitAssignment) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto step = doc.SerializeIfc4();
    ASSERT_TRUE(step.ok);
    EXPECT_NE(step.value.find("IFCUNITASSIGNMENT"), std::string::npos);

    const auto okVal = IfcDocument::ValidateIfc4Text(step.value);
    ASSERT_TRUE(okVal.ok) << okVal.error;
    EXPECT_GT(okVal.value, 30);

    EXPECT_FALSE(IfcDocument::ValidateIfc4Text("BAD DATA").ok);
    EXPECT_FALSE(IfcDocument::ValidateIfc4Text("ISO-10303-21;\n#1=IFCPROJECT((();\nEND-ISO-10303-21;").ok);
}

TEST(Top50Tests, GltfExporterProducesValidGltf2Json) {
    BimViewerSession session;
    const auto g = GltfExporter::ExportSceneGltfJson(session.BuildRenderScene());
    ASSERT_TRUE(g.ok) << g.error;
    EXPECT_NE(g.value.find("\"version\": \"2.0\""), std::string::npos);
    EXPECT_NE(g.value.find("data:application/octet-stream;base64,"), std::string::npos);
    EXPECT_NE(g.value.find("BEAM_1"), std::string::npos);
}

TEST(Top50Tests, SheetsS201E101AndFloorPlanSwingArcNorthArrow) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto s201 = SheetComposer::ComposeSheetSvg(doc, SheetComposer::BuildDefaultS201Sheet(doc));
    ASSERT_TRUE(s201.ok) << s201.error;
    EXPECT_NE(s201.value.find("S201"), std::string::npos);

    const auto e101 = SheetComposer::ComposeSheetSvg(doc, SheetComposer::BuildDefaultE101Sheet(doc));
    ASSERT_TRUE(e101.ok) << e101.error;
    EXPECT_NE(e101.value.find("E101"), std::string::npos);

    const auto fp = Drawing2DGenerator::GenerateFloorPlanSvg(doc, "LVL_1");
    ASSERT_TRUE(fp.ok);
    EXPECT_NE(fp.value.find("<path d=\"M "), std::string::npos); // door swing arc
    EXPECT_NE(fp.value.find("<polygon points="), std::string::npos); // north arrow
}

TEST(Top50Tests, Mcp42ToolsAndResourcesEndpoints) {
    BimMcpServer srv;
    const std::string rList = srv.HandleJsonLine(R"({"jsonrpc":"2.0","id":1,"method":"resources/list","params":{}})");
    EXPECT_NE(rList.find("bim://summary"), std::string::npos);
    EXPECT_NE(rList.find("bim://clashes"), std::string::npos);
    EXPECT_NE(rList.find("bim://sheets/G001"), std::string::npos);

    const std::string rRead = srv.HandleJsonLine(R"({"jsonrpc":"2.0","id":2,"method":"resources/read","params":{"uri":"bim://summary"}})");
    EXPECT_NE(rRead.find("Spark Designer 3-Story Office"), std::string::npos);

    const std::string tList = srv.HandleJsonLine(R"({"jsonrpc":"2.0","id":3,"method":"tools/list","params":{}})");
    EXPECT_NE(tList.find("bim_generate_bay_grid"), std::string::npos);
    EXPECT_NE(tList.find("bim_offset_wall"), std::string::npos);
    EXPECT_NE(tList.find("bim_add_ramp"), std::string::npos);
    EXPECT_NE(tList.find("bim_check_ada_and_stairs"), std::string::npos);
    EXPECT_NE(tList.find("bim_concrete_pour_estimate"), std::string::npos);
    EXPECT_NE(tList.find("bim_steel_tonnage"), std::string::npos);
    EXPECT_NE(tList.find("bim_export_gltf"), std::string::npos);

    const std::string poured = srv.HandleJsonLine(R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"bim_concrete_pour_estimate","arguments":{}}})");
    EXPECT_NE(poured.find("trucks10Yd3"), std::string::npos);
}
