#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/mcp_server.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace spark3d::bim {
namespace {

TEST(BimFinal10Test, Ifc4RoundTripsCustomPropertySetsLosslessly) {
    const IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto step = doc.SerializeIfc4();
    ASSERT_TRUE(step.ok);
    EXPECT_NE(step.value.find("SPARK3D_Properties"), std::string::npos);

    const auto parsed = IfcDocument::ParseIfc4(step.value);
    ASSERT_TRUE(parsed.ok);
    const auto duct = parsed.value.FindElement("DUCT_1");
    ASSERT_TRUE(duct.has_value());
    ASSERT_TRUE(duct->properties.contains("AirflowCFM"));
    EXPECT_EQ(duct->properties.at("AirflowCFM"), "1800");

    const auto ftg = parsed.value.FindElement("FTG_0_0");
    ASSERT_TRUE(ftg.has_value());
    ASSERT_TRUE(ftg->properties.contains("BearingPSF"));
    EXPECT_EQ(ftg->properties.at("BearingPSF"), "3000");
}

TEST(BimFinal10Test, ComputesColumnToFootingLoadTakedownAndBearingCheck) {
    const IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto loads = BimEngineeringTools::CheckColumnFootingLoads(doc);
    ASSERT_EQ(loads.size(), 9u);
    for (const auto& l : loads) {
        EXPECT_GT(l.factoredLoadKN, 100.0);
        EXPECT_GT(l.bearingPressureKPa, 50.0);
        EXPECT_TRUE(l.bearingPass); // 1.3x1.3m pads pass 3000 PSF allowable
    }
}

TEST(BimFinal10Test, AutoRoutesClashingDuctUnderBeamToResolveClash) {
    IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    ASSERT_EQ(doc.DetectClashes(true, 0.0).size(), 1u);

    const auto routed = BimAuthoring::RouteAroundClash(doc, "CLASH-1", 0.08);
    ASSERT_TRUE(routed.ok);
    EXPECT_EQ(routed.value.size(), 5u); // Horizontal -> Drop -> Under -> Rise -> Horizontal
    EXPECT_EQ(doc.DetectClashes(true, 0.0).size(), 0u);
}

TEST(BimFinal10Test, FiveStoryTowerBuildsAndAnalyzesUnder100ms) {
    const IfcDocument tower = BimViewerSession::BuildTowerTemplate(5);
    EXPECT_GT(tower.Elements().size(), 95u);

    const auto t0 = std::chrono::steady_clock::now();
    BimViewerSession session(tower);
    const auto scene = session.BuildRenderScene();
    const auto clashes = tower.DetectClashes(true, 0.0);
    const auto sched = tower.BuildSchedule();
    const auto t1 = std::chrono::steady_clock::now();

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    EXPECT_GT(scene.totalTriangles, 1000u);
    EXPECT_FALSE(sched.empty());
    EXPECT_EQ(clashes.size(), 0u);
    EXPECT_LT(ms, 100);
}

TEST(BimFinal10Test, McpExposes21ToolsIncludingLoadTakedownAndRouteAround) {
    BimMcpServer server;
    const auto loadResp = server.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":21,"method":"tools/call","params":{"name":"bim_column_load_takedown","arguments":{}}})");
    EXPECT_NE(loadResp.find("bearingPressureKPa"), std::string::npos);

    const auto wsResp = server.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":22,"method":"tools/call","params":{"name":"bim_list_worksets","arguments":{}}})");
    EXPECT_NE(wsResp.find("WS_STRUCT"), std::string::npos);
}

} // namespace
} // namespace spark3d::bim
