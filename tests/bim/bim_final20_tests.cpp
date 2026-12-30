#include <gtest/gtest.h>

#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/mcp_server.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sheet_composer.hpp"

using namespace spark3d::bim;

TEST(Final20Tests, Ifc4EmitsFullSpatialHierarchyWithRelAggregates) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto step = doc.SerializeIfc4();
    ASSERT_TRUE(step.ok) << step.error;
    EXPECT_NE(step.value.find("IFCSITE"), std::string::npos);
    EXPECT_NE(step.value.find("IFCBUILDING("), std::string::npos);
    EXPECT_NE(step.value.find("IFCRELAGGREGATES"), std::string::npos);

    const auto parsed = IfcDocument::ParseIfc4(step.value);
    ASSERT_TRUE(parsed.ok) << parsed.error;
    EXPECT_EQ(parsed.value.Elements().size(), doc.Elements().size());
}

TEST(Final20Tests, FootingRecommendationPipeSizingAndDaylightWfr) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();

    const auto ftgs = BimEngineeringTools::CheckColumnFootingLoads(doc);
    ASSERT_FALSE(ftgs.empty());
    for (const auto& f : ftgs) {
        EXPECT_GT(f.recommendedSideM, 0.0);
    }

    const auto pipe = BimEngineeringTools::ComputePipeSizing(doc);
    EXPECT_GT(pipe.wsfuEstimate, 0.0);
    EXPECT_GT(pipe.peakGpm, 0.0);
    EXPECT_GE(pipe.recommendedSupplyDiaMm, 25.0);
    EXPECT_GE(pipe.recommendedDrainDiaMm, 75.0);

    const auto wfr = BimEngineeringTools::CheckDaylightWfr(doc);
    ASSERT_FALSE(wfr.empty());
    EXPECT_GT(wfr.front().floorAreaM2, 0.0);
}

TEST(Final20Tests, CoverSheetG001AndFloorPlanScaleBar) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto g001 = SheetComposer::ComposeCoverSheetSvg(doc);
    ASSERT_TRUE(g001.ok) << g001.error;
    EXPECT_NE(g001.value.find("G001"), std::string::npos);
    EXPECT_NE(g001.value.find("SHEET INDEX"), std::string::npos);
    EXPECT_NE(g001.value.find("A301"), std::string::npos);

    const auto fp = Drawing2DGenerator::GenerateFloorPlanSvg(doc, "LVL_1");
    ASSERT_TRUE(fp.ok) << fp.error;
    EXPECT_NE(fp.value.find("2 m"), std::string::npos);
    EXPECT_NE(fp.value.find("4 m"), std::string::npos);
}

TEST(Final20Tests, McpServerExposes35ToolsAndRunsNewChecks) {
    BimMcpServer srv;
    const std::string listResp = srv.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/list","params":{}})");
    EXPECT_NE(listResp.find("bim_column_footing_recommendations"), std::string::npos);
    EXPECT_NE(listResp.find("bim_pipe_sizing_check"), std::string::npos);
    EXPECT_NE(listResp.find("bim_daylight_wfr_check"), std::string::npos);
    EXPECT_NE(listResp.find("bim_export_cover_sheet_svg"), std::string::npos);

    const std::string pipeResp = srv.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"bim_pipe_sizing_check","arguments":{}}})");
    EXPECT_NE(pipeResp.find("supplyDiaMm"), std::string::npos);
}
