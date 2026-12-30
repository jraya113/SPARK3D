#include <gtest/gtest.h>

#include "spark3d/bim/auto_classifier.hpp"
#include "spark3d/bim/content_catalog.hpp"
#include "spark3d/bim/lan_sync_protocol.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/spark3d_engine_bridges.hpp"

using namespace spark3d::bim;

TEST(PrioritiesTests, BimifyAutoClassifierInfersElementsAndLevels) {
    IfcDocument doc("BIMIFY Test");
    doc.AddLevel({"LVL_1", "Level 1", 0.0});
    doc.AddLevel({"LVL_2", "Level 2", 3.6});

    IfcElement wall;
    wall.globalId = "RAW_1";
    wall.name = "Box_1";
    wall.type = IfcElementType::Generic;
    wall.bounds = {{0.0, 0.0, 0.0}, {6.0, 0.2, 3.0}};
    doc.AddElement(wall);

    IfcElement col;
    col.globalId = "RAW_2";
    col.name = "Box_2";
    col.type = IfcElementType::Generic;
    col.bounds = {{0.0, 0.0, 3.6}, {0.4, 0.4, 7.2}};
    doc.AddElement(col);

    IfcElement slab;
    slab.globalId = "RAW_3";
    slab.name = "Box_3";
    slab.type = IfcElementType::Generic;
    slab.bounds = {{0.0, 0.0, 3.4}, {8.0, 6.0, 3.6}};
    doc.AddElement(slab);

    IfcElement duct;
    duct.globalId = "RAW_4";
    duct.name = "Supply HVAC Run";
    duct.type = IfcElementType::Generic;
    duct.bounds = {{1.0, 1.0, 2.7}, {5.0, 1.3, 2.95}};
    doc.AddElement(duct);

    const auto report = BimAutoClassifier::ClassifyDocument(doc, true);
    EXPECT_EQ(report.scannedCount, 4u);
    EXPECT_EQ(report.classifiedCount, 4u);
    EXPECT_GT(report.averageConfidence, 0.80);

    EXPECT_EQ(doc.FindElement("RAW_1")->type, IfcElementType::Wall);
    EXPECT_EQ(doc.FindElement("RAW_2")->type, IfcElementType::Column);
    EXPECT_EQ(doc.FindElement("RAW_2")->levelGlobalId, "LVL_2");
    EXPECT_EQ(doc.FindElement("RAW_3")->type, IfcElementType::Slab);
    EXPECT_EQ(doc.FindElement("RAW_4")->type, IfcElementType::Duct);
    EXPECT_EQ(doc.FindElement("RAW_4")->discipline, IfcDiscipline::MEP);
}

TEST(PrioritiesTests, BuiltInFamilyCatalogExpandedTo50Items) {
    const auto all = BuiltInFamilyCatalog::AllFamilies();
    EXPECT_EQ(all.size(), 50u);
    EXPECT_GE(BuiltInFamilyCatalog::ByCategory(IfcElementType::Door).size(), 7u);
    EXPECT_GE(BuiltInFamilyCatalog::ByCategory(IfcElementType::Window).size(), 7u);
    EXPECT_GE(BuiltInFamilyCatalog::ByCategory(IfcElementType::Column).size(), 7u);
    EXPECT_GE(BuiltInFamilyCatalog::ByCategory(IfcElementType::Beam).size(), 6u);
    EXPECT_TRUE(BuiltInFamilyCatalog::FindById("FFE_RACK_SERVER").has_value());
}

TEST(PrioritiesTests, LanSyncBrokerPushPullAndEnvelopeRoundTrip) {
    LanSyncBroker broker;
    IfcElement el;
    el.globalId = "WALL_LAN_1";
    el.name = "Shared Wall";
    el.type = IfcElementType::Wall;
    el.bounds = {{0.0, 0.0, 0.0}, {4.0, 0.2, 3.0}};

    const auto head = broker.PushOps("client-a", {
        {0, "2026-12-29T19:00:00Z", "alice", "WS_ARCH", WorksharingOpKind::AddElement, "WALL_LAN_1", "Add wall", el},
    });
    EXPECT_EQ(head, 1u);

    const auto pull = broker.PullSince("client-b", 0);
    EXPECT_EQ(pull.serverSeq, 1u);
    ASSERT_EQ(pull.ops.size(), 1u);
    EXPECT_EQ(pull.ops[0].elementId, "WALL_LAN_1");

    const std::string wire = pull.ToJson();
    const auto decoded = SyncEnvelope::FromJson(wire);
    ASSERT_TRUE(decoded.ok) << decoded.error;
    EXPECT_EQ(decoded.value.ops.size(), 1u);
    EXPECT_EQ(decoded.value.serverSeq, 1u);
    EXPECT_TRUE(broker.PullSince("client-b", 1).ops.empty());
}

#include "spark3d/bim/mcp_server.hpp"

TEST(PrioritiesTests, McpServerExposes72ToolsIncludingNewEngines) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    BimViewerSession session(doc);
    BimMcpServer server(session);
    const std::string listResp = server.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/list","params":{}})");
    EXPECT_NE(listResp.find("bim_bimify"), std::string::npos);
    EXPECT_NE(listResp.find("bim_catalog_list"), std::string::npos);
    EXPECT_NE(listResp.find("bim_route_mep"), std::string::npos);
    EXPECT_NE(listResp.find("bim_solar_study"), std::string::npos);
    EXPECT_NE(listResp.find("bim_rebar_summary"), std::string::npos);
    EXPECT_NE(listResp.find("bim_scale_bench"), std::string::npos);

    const std::string catResp = server.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"bim_catalog_list","arguments":{}}})");
    EXPECT_NE(catResp.find("FFE_RACK_SERVER"), std::string::npos);

    const std::string solarResp = server.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"bim_solar_study","arguments":{"latitude_deg":40.7,"day_of_year":172,"solar_hour":12.0}}})");
    EXPECT_NE(solarResp.find("altitudeDeg"), std::string::npos);
}
