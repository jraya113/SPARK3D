#include <gtest/gtest.h>

#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/mcp_server.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sheet_composer.hpp"

using namespace spark3d::bim;

TEST(Next20Tests, Ifc4EmitsMaterialsAssociationsAndGridAxes) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto step = doc.SerializeIfc4();
    ASSERT_TRUE(step.ok) << step.error;
    EXPECT_NE(step.value.find("IFCMATERIAL"), std::string::npos);
    EXPECT_NE(step.value.find("IFCRELASSOCIATESMATERIAL"), std::string::npos);
    EXPECT_NE(step.value.find("IFCGRIDAXIS"), std::string::npos);

    const auto parsed = IfcDocument::ParseIfc4(step.value);
    ASSERT_TRUE(parsed.ok) << parsed.error;
    EXPECT_EQ(parsed.value.Elements().size(), doc.Elements().size());
}

TEST(Next20Tests, ColumnAxialFanPowerFacadeWwrAndEgressChecks) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();

    const auto cols = BimEngineeringTools::CheckColumnAxial(doc);
    ASSERT_FALSE(cols.empty());
    for (const auto& c : cols) {
        EXPECT_GT(c.capacityKN, 0.0);
        EXPECT_GT(c.slendernessKLr, 0.0);
    }

    const auto fan = BimEngineeringTools::ComputeFanPowerSummary(doc);
    EXPECT_GT(fan.totalAirflowCfm, 0.0);
    EXPECT_GT(fan.worstPressureDropPa, 0.0);
    EXPECT_GT(fan.estimatedFanPowerKW, 0.0);
    EXPECT_GT(fan.estimatedFanPowerHp, 0.0);

    const auto fac = BimEngineeringTools::ComputeFacadeWwrBreakdown(doc);
    EXPECT_GT(fac.southWallM2 + fac.northWallM2 + fac.westWallM2, 0.0);
    EXPECT_GT(fac.southWindowM2 + fac.northWindowM2, 0.0);

    const auto sp = BimAuthoring::AddRoomSpace(doc, "SP_EG", "Open Office", "LVL_1", 1.0, 1.0, 10.0, 10.0, 3.0, 20);
    ASSERT_TRUE(sp.ok);
    const auto eg = BimEngineeringTools::CheckEgressDistances(doc);
    ASSERT_FALSE(eg.empty());
    EXPECT_TRUE(eg.back().pass);
    EXPECT_GT(eg.back().travelDistanceM, 0.0);
}

TEST(Next20Tests, FloorPlanMepTagsColorLegendAndP101ScheduleColumns) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    ASSERT_TRUE(BimAuthoring::AddRoomSpace(doc, "SP_COL", "Lobby", "LVL_1", 1.0, 1.0, 5.0, 5.0, 3.0, 10).ok);

    const auto fp = Drawing2DGenerator::GenerateFloorPlanSvg(doc, "LVL_1");
    ASSERT_TRUE(fp.ok) << fp.error;
    EXPECT_NE(fp.value.find("CFM"), std::string::npos);
    EXPECT_NE(fp.value.find("ROOM COLOR SCHEME"), std::string::npos);

    const auto p101 = SheetComposer::ComposeScheduleSheetSvg(doc);
    ASSERT_TRUE(p101.ok) << p101.error;
    EXPECT_NE(p101.value.find("W x H (m)"), std::string::npos);
    EXPECT_NE(p101.value.find("AREA (m2)"), std::string::npos);
    EXPECT_NE(p101.value.find("FIRE"), std::string::npos);
}

TEST(Next20Tests, McpServerExposes31ToolsAndExecutesNewTools) {
    BimMcpServer srv;
    const std::string listResp = srv.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/list","params":{}})");
    EXPECT_NE(listResp.find("bim_move_element"), std::string::npos);
    EXPECT_NE(listResp.find("bim_add_mep_fixture"), std::string::npos);
    EXPECT_NE(listResp.find("bim_array_room_fixtures"), std::string::npos);
    EXPECT_NE(listResp.find("bim_column_axial_check"), std::string::npos);
    EXPECT_NE(listResp.find("bim_egress_check"), std::string::npos);

    const std::string mvResp = srv.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"bim_move_element","arguments":{"element_id":"DUCT_1","dx":0.5,"dy":0.0,"dz":0.0}}})");
    EXPECT_NE(mvResp.find("Moved DUCT_1"), std::string::npos);

    const std::string axResp = srv.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"bim_column_axial_check","arguments":{}}})");
    EXPECT_NE(axResp.find("utilization"), std::string::npos);
}
