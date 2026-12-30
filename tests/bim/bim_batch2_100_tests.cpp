#include <gtest/gtest.h>

#include "spark3d/bim/engineering_advanced.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/mcp_server.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sheet_composer.hpp"

using namespace spark3d::bim;

TEST(Batch2Tests, AdvancedStructuralMepEnergyAndCatalog) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();

    const auto drift = BimEngineeringAdvanced::CheckStoryDrift(doc);
    EXPECT_GT(drift.lateralDriftMm, 0.0);
    EXPECT_GT(drift.allowableDriftMm, 0.0);

    const auto ecc = BimEngineeringAdvanced::CheckFootingEccentricity(doc);
    ASSERT_FALSE(ecc.empty());
    EXPECT_GT(ecc.front().kernLimitM, 0.0);

    const auto snow = BimEngineeringAdvanced::ComputeSnowLoadAsce7(doc);
    EXPECT_GT(snow.totalRoofSnowKN, 0.0);

    const auto vib = BimEngineeringAdvanced::CheckFloorVibration(doc);
    EXPECT_TRUE(vib.pass);

    const auto fix = BimEngineeringAdvanced::EstimatePlumbingFixturesIpc(doc);
    EXPECT_GE(fix.waterClosets, 2);
    EXPECT_GE(fix.adaStalls, 2);

    const auto iecc = BimEngineeringAdvanced::CheckIeccEnvelope(doc, 4);
    EXPECT_GT(iecc.requiredRoofR, 0.0);

    const auto leed = BimEngineeringAdvanced::ComputeLeedPrecheck(doc);
    EXPECT_GE(leed.estimatedCredits, 38);
    EXPECT_GT(leed.rainwaterCisternL, 0.0);

    const auto cat = BimEngineeringAdvanced::SeedAndAuditCatalog(doc);
    EXPECT_EQ(cat.steelShapesSeeded, 4);
    EXPECT_EQ(cat.concreteSectionsSeeded, 3);
    EXPECT_GT(BimEngineeringAdvanced::PurgeUnusedFamilyTypes(doc), 0);
}

TEST(Batch2Tests, IfcGridContainerAndAll14SheetsWellFormedSvg) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto step = doc.SerializeIfc4();
    ASSERT_TRUE(step.ok);
    EXPECT_NE(step.value.find("IFCGRID("), std::string::npos);

    const std::vector<Result<std::string>> svgs = {
        SheetComposer::ComposeCoverSheetSvg(doc),
        SheetComposer::ComposeSheetSvg(doc, SheetComposer::BuildDefaultA101Sheet(doc)),
        SheetComposer::ComposeSheetSvg(doc, SheetComposer::BuildDefaultA201Sheet(doc)),
        SheetComposer::ComposeSheetSvg(doc, SheetComposer::BuildDefaultA301Sheet(doc)),
        SheetComposer::ComposeStairDetailSheetSvg(doc),
        SheetComposer::ComposeDoorWindowLegendSheetSvg(doc),
        SheetComposer::ComposeSheetSvg(doc, SheetComposer::BuildDefaultS101Sheet(doc)),
        SheetComposer::ComposeSheetSvg(doc, SheetComposer::BuildDefaultS201Sheet(doc)),
        SheetComposer::ComposeSheetSvg(doc, SheetComposer::BuildDefaultM101Sheet(doc)),
        SheetComposer::ComposePlumbingRiserSheetSvg(doc),
        SheetComposer::ComposeSheetSvg(doc, SheetComposer::BuildDefaultE101Sheet(doc)),
        SheetComposer::ComposeSiteSheetSvg(doc),
        SheetComposer::ComposeScheduleSheetSvg(doc),
        SheetComposer::ComposeComplianceSheetSvg(doc),
    };
    EXPECT_EQ(svgs.size(), 14u);
    for (const auto& s : svgs) {
        ASSERT_TRUE(s.ok) << s.error;
        EXPECT_NE(s.value.find("<svg"), std::string::npos);
        EXPECT_NE(s.value.find("</svg>"), std::string::npos);
    }
}

TEST(Batch2Tests, Mcp60Tools4PromptsAndChecks) {
    BimMcpServer srv;
    const std::string pList = srv.HandleJsonLine(R"({"jsonrpc":"2.0","id":1,"method":"prompts/list","params":{}})");
    EXPECT_NE(pList.find("structural_review"), std::string::npos);
    EXPECT_NE(pList.find("sustainability_review"), std::string::npos);

    const std::string tList = srv.HandleJsonLine(R"({"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}})");
    EXPECT_NE(tList.find("bim_check_story_drift"), std::string::npos);
    EXPECT_NE(tList.find("bim_check_footing_eccentricity"), std::string::npos);
    EXPECT_NE(tList.find("bim_check_ventilation_62_1"), std::string::npos);
    EXPECT_NE(tList.find("bim_estimate_plumbing_fixtures"), std::string::npos);
    EXPECT_NE(tList.find("bim_check_snow_load"), std::string::npos);
    EXPECT_NE(tList.find("bim_check_floor_vibration"), std::string::npos);
    EXPECT_NE(tList.find("bim_check_iecc_envelope"), std::string::npos);
    EXPECT_NE(tList.find("bim_leed_precheck"), std::string::npos);
    EXPECT_NE(tList.find("bim_purge_unused_types"), std::string::npos);

    const std::string leedResp = srv.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"bim_leed_precheck","arguments":{}}})");
    EXPECT_NE(leedResp.find("tier"), std::string::npos);
}
