#include <gtest/gtest.h>

#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/dxf_exporter.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/mcp_server.hpp"
#include "spark3d/bim/project_report.hpp"
#include "spark3d/bim/project_sidecar.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sheet_composer.hpp"
#include "spark3d/bim/worksets.hpp"

using namespace spark3d::bim;

TEST(Top20Tests, DxfExporterFloorPlanSectionElevation) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto fp = DxfExporter::ExportFloorPlanDxf(doc, "LVL_1");
    ASSERT_TRUE(fp.ok) << fp.error;
    EXPECT_NE(fp.value.find("AC1009"), std::string::npos);
    EXPECT_NE(fp.value.find("A-WALL"), std::string::npos);
    EXPECT_NE(fp.value.find("S-GRID"), std::string::npos);
    EXPECT_NE(fp.value.find("EOF"), std::string::npos);

    const auto sec = DxfExporter::ExportSectionDxf(doc, 'Y', 6.0);
    ASSERT_TRUE(sec.ok) << sec.error;
    EXPECT_NE(sec.value.find("SECTION Y"), std::string::npos);

    const auto elev = DxfExporter::ExportElevationDxf(doc, ElevationDirection::South);
    ASSERT_TRUE(elev.ok) << elev.error;
    EXPECT_NE(elev.value.find("ELEVATION: SOUTH"), std::string::npos);
}

TEST(Top20Tests, ProjectSidecarRoundTrip) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    BimWorksetManager wm;
    wm.SetWorksetVisible("WS_MEP", false);
    wm.SetActiveDesignOption("Scheme B");
    ProjectMetadata meta;
    meta.clientName = "Acme Corp";
    meta.address = "420 BIM Plaza";
    meta.drawnBy = "Alice";
    meta.checkedBy = "Bob";
    meta.revisions.push_back({"01", "Issued for Permit", "2026-12-29"});
    std::vector<SavedCameraView> cams = {{"Lobby", {2.0, 2.0, 1.65}, 45.0, 0.0}};

    const auto sc = ProjectSidecarIO::Capture(doc, wm, meta, cams);
    const std::string jsonStr = ProjectSidecarIO::SerializeJson(sc);
    const auto parsed = ProjectSidecarIO::ParseJson(jsonStr);
    ASSERT_TRUE(parsed.ok) << parsed.error;
    EXPECT_EQ(parsed.value.metadata.clientName, "Acme Corp");
    EXPECT_EQ(parsed.value.metadata.address, "420 BIM Plaza");
    ASSERT_EQ(parsed.value.metadata.revisions.size(), 1u);
    ASSERT_EQ(parsed.value.savedCameras.size(), 1u);
    EXPECT_EQ(parsed.value.activeDesignOption, "Scheme B");

    BimWorksetManager wm2;
    IfcDocument doc2("Empty");
    ProjectSidecarIO::ApplyTo(parsed.value, doc2, wm2);
    EXPECT_EQ(doc2.ProjectName(), doc.ProjectName());
    EXPECT_FALSE(wm2.IsWorksetVisible("WS_MEP"));
    EXPECT_EQ(wm2.ActiveDesignOption(), "Scheme B");
}

TEST(Top20Tests, RcpSvgAndA301SheetWithKeynotesAndMetadata) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto rcp = Drawing2DGenerator::GenerateRcpSvg(doc, "LVL_1");
    ASSERT_TRUE(rcp.ok) << rcp.error;
    EXPECT_NE(rcp.value.find("Reflected Ceiling Plan"), std::string::npos);

    auto a301 = SheetComposer::BuildDefaultA301Sheet(doc);
    EXPECT_TRUE(a301.keynotes.empty()) << "nothing is made up";
    a301.keynotes = {"D1: Gypsum ceiling"};
    a301.clientName = "Vertex Holdings";
    a301.projectAddress = "777 Skyline Ave";
    const auto svg = SheetComposer::ComposeSheetSvg(doc, a301);
    ASSERT_TRUE(svg.ok) << svg.error;
    EXPECT_NE(svg.value.find("A301"), std::string::npos);
    EXPECT_NE(svg.value.find("KEYNOTES"), std::string::npos);
    EXPECT_NE(svg.value.find("Vertex Holdings"), std::string::npos);
    EXPECT_NE(svg.value.find("777 Skyline Ave"), std::string::npos);

    const auto sec = Drawing2DGenerator::GenerateSectionSvg(doc, 'Y', 6.0);
    ASSERT_TRUE(sec.ok);
    EXPECT_NE(sec.value.find("<circle"), std::string::npos); // grid bubbles
}

TEST(Top20Tests, Ifc4EmitsOpeningsVoidsAndSpatialContainment) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto step = doc.SerializeIfc4();
    ASSERT_TRUE(step.ok) << step.error;
    EXPECT_NE(step.value.find("IFCRELCONTAINEDINSPATIALSTRUCTURE"), std::string::npos);
    EXPECT_NE(step.value.find("IFCOPENINGELEMENT"), std::string::npos);
    EXPECT_NE(step.value.find("IFCRELVOIDSELEMENT"), std::string::npos);
}

TEST(Top20Tests, MepFixturesAndRoomArray) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto fix = BimAuthoring::AddMepFixture(doc, "DIFF_1", "Supply Diffuser", "LVL_1", "Diffuser", {3.0, 3.0, 2.8});
    ASSERT_TRUE(fix.ok) << fix.error;
    const auto el = doc.FindElement("DIFF_1");
    ASSERT_TRUE(el.has_value());
    EXPECT_EQ(el->properties.at("FixtureKind"), "Diffuser");

    const auto sp = BimAuthoring::AddRoomSpace(doc, "SP_TEST", "Conf Room", "LVL_1", 1.0, 1.0, 7.0, 7.0, 3.0, 12);
    ASSERT_TRUE(sp.ok) << sp.error;
    const auto arr = BimAuthoring::AutoArrayRoomFixtures(doc, "SP_TEST", "Luminaire", 3.0, 3.0);
    ASSERT_TRUE(arr.ok) << arr.error;
    EXPECT_GE(arr.value.size(), 4u);
}

TEST(Top20Tests, LateralLoadAshraeWwrAndEscalatedCostCsv) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto lat = BimEngineeringTools::CheckLateralBaseShear(doc);
    EXPECT_GT(lat.buildingHeightM, 0.0);
    EXPECT_GT(lat.governingBaseShearKN, 0.0);
    EXPECT_GT(lat.estimatedCapacityKN, 0.0);

    const auto env = BimEngineeringTools::ComputeEnvelopeMetrics(doc);
    EXPECT_DOUBLE_EQ(env.maxAllowedWwrPct, 40.0);
    EXPECT_GT(env.assumedWindowUValue, 0.0);

    const std::string csv = BimEngineeringTools::ExportEscalatedCostCsv(doc);
    EXPECT_NE(csv.find("MaterialUSD,LaborUSD,OverheadUSD,ContingencyUSD,TotalUSD"), std::string::npos);
    EXPECT_NE(csv.find("TOTAL,ALL,ALL"), std::string::npos);

    const std::string html = BimProjectReport::GenerateHtmlReport(doc);
    EXPECT_NE(html.find("ASHRAE 90.1 WWR"), std::string::npos);
    EXPECT_NE(html.find("Lateral Base Shear"), std::string::npos);
}

TEST(Top20Tests, WorksetFilteringInRenderScene) {
    BimViewerSession session;
    const std::size_t allNodes = session.BuildRenderScene().nodes.size();
    session.SetWorksetVisible("WS_MEP", false);
    const std::size_t noMepNodes = session.BuildRenderScene().nodes.size();
    EXPECT_LT(noMepNodes, allNodes);
    session.SetWorksetVisible("WS_MEP", true);
    EXPECT_EQ(session.BuildRenderScene().nodes.size(), allNodes);
}

TEST(Top20Tests, McpServerExposes26Tools) {
    BimMcpServer srv;
    const std::string listResp = srv.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/list","params":{}})");
    EXPECT_NE(listResp.find("bim_align_elements"), std::string::npos);
    EXPECT_NE(listResp.find("bim_export_dxf"), std::string::npos);
    EXPECT_NE(listResp.find("bim_export_bcf_xml"), std::string::npos);
    EXPECT_NE(listResp.find("bim_save_project"), std::string::npos);
    EXPECT_NE(listResp.find("bim_lateral_load_check"), std::string::npos);

    const std::string latResp = srv.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"bim_lateral_load_check","arguments":{}}})");
    EXPECT_NE(latResp.find("governingBaseShearKN"), std::string::npos);
    EXPECT_NE(latResp.find("adequate"), std::string::npos);
}
