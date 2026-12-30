#include <gtest/gtest.h>

#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_systems.hpp"
#include "spark3d/bim/export_formats.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/mcp_server.hpp"
#include "spark3d/bim/project_sidecar.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sheet_composer.hpp"

using namespace spark3d::bim;

TEST(Top100Tests, BuildingSystemsStructuralMepEnergyAndAcoustics) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    EXPECT_FALSE(BimBuildingSystems::CheckBeamShear(doc).empty());
    EXPECT_FALSE(BimBuildingSystems::CheckPunchingShear(doc).empty());
    EXPECT_GT(BimBuildingSystems::EstimateSprinklersNfpa13(doc).headCount, 0);
    const auto el = BimBuildingSystems::EstimateElectricalAndLpd(doc);
    EXPECT_GT(el.totalKva, 0.0);
    EXPECT_TRUE(el.lpdAshraePass);
    const auto th = BimBuildingSystems::EstimateThermalPvAndLcc(doc);
    EXPECT_GT(th.totalUaWPerK, 0.0);
    EXPECT_GT(th.lifecycle30YrNpvUsd, 0.0);
    EXPECT_GT(BimBuildingSystems::EstimateRoomRt60Seconds(120.0), 0.1);
}

TEST(Top100Tests, CobieGeoJsonAndBinaryStlExports) {
    BimViewerSession session;
    const auto& doc = session.Document();
    const std::string spaces = BimExportFormats::ExportCobieSpacesCsv(doc);
    EXPECT_NE(spaces.find("GrossAreaM2"), std::string::npos);
    const std::string comps = BimExportFormats::ExportCobieComponentsCsv(doc);
    EXPECT_NE(comps.find("BEAM_1"), std::string::npos);
    const std::string gj = BimExportFormats::ExportFootprintGeoJson(doc);
    EXPECT_NE(gj.find("FeatureCollection"), std::string::npos);
    const auto stl = BimExportFormats::ExportSceneBinaryStl(session.BuildRenderScene());
    ASSERT_GT(stl.size(), 84u);
    EXPECT_EQ((stl.size() - 84u) % 50u, 0u);
}

TEST(Top100Tests, Ifc4FillsOpeningsAndBidirectionalBcf21Xml) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto step = doc.SerializeIfc4();
    ASSERT_TRUE(step.ok);
    EXPECT_NE(step.value.find("IFCOPENINGELEMENT"), std::string::npos);
    EXPECT_NE(step.value.find("IFCRELFILLSELEMENT"), std::string::npos);

    const auto topics = doc.BuildBcfTopicsFromClashes(doc.DetectClashes(true, 0.0));
    const auto xml = IfcDocument::SerializeBcf21Xml(topics);
    ASSERT_TRUE(xml.ok);
    const auto parsed = IfcDocument::ParseBcf21Xml(xml.value);
    ASSERT_TRUE(parsed.ok) << parsed.error;
    EXPECT_EQ(parsed.value.size(), topics.size());
    EXPECT_FALSE(IfcDocument::ParseBcf21Xml("<bad/>").ok);
}

TEST(Top100Tests, ParapetElevatorCoreAndComplianceSiteSheets) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto par = BimAuthoring::AddParapetWalls(doc, "ROOF_1");
    ASSERT_TRUE(par.ok);
    EXPECT_EQ(par.value.size(), 4u);
    const auto core = BimAuthoring::AddElevatorCore(doc, "CORE_1", 8.0, 8.0);
    ASSERT_TRUE(core.ok);
    EXPECT_EQ(core.value.size(), 3u);

    const auto p201 = SheetComposer::ComposeComplianceSheetSvg(doc);
    ASSERT_TRUE(p201.ok);
    EXPECT_NE(p201.value.find("P201"), std::string::npos);
    const auto c101 = SheetComposer::ComposeSiteSheetSvg(doc);
    ASSERT_TRUE(c101.ok);
    EXPECT_NE(c101.value.find("C101"), std::string::npos);
}

TEST(Top100Tests, Mcp51Tools6ResourcesAndPrompts) {
    BimMcpServer srv;
    const std::string pList = srv.HandleJsonLine(R"({"jsonrpc":"2.0","id":1,"method":"prompts/list","params":{}})");
    EXPECT_NE(pList.find("clash_review"), std::string::npos);
    EXPECT_NE(pList.find("code_audit"), std::string::npos);

    const std::string rList = srv.HandleJsonLine(R"({"jsonrpc":"2.0","id":2,"method":"resources/list","params":{}})");
    EXPECT_NE(rList.find("bim://schedules/qto"), std::string::npos);
    EXPECT_NE(rList.find("bim://compliance"), std::string::npos);

    const std::string valResp = srv.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"bim_validate_ifc4","arguments":{}}})");
    EXPECT_NE(valResp.find("IFC4 VALID"), std::string::npos);
}

TEST(Top100Tests, FuzzMalformedParsersNeverCrash) {
    for (const char* bad : {"", "garbage", "{}", "ISO-10303-21;\n#1=(((;;\nEND-ISO-10303-21;", "<Markup><Topic"}) {
        (void)IfcDocument::ParseIfc4(bad);
        (void)IfcDocument::ValidateIfc4Text(bad);
        (void)IfcDocument::ParseBcf21Xml(bad);
        (void)ProjectSidecarIO::ParseJson(bad);
    }
    SUCCEED();
}
