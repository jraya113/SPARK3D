#include "spark3d/bim/mcp_server.hpp"

#include <gtest/gtest.h>

namespace spark3d::bim {
namespace {

TEST(BimMcpTest, HandlesInitializeListSummaryAddWallAndClashAutoFix) {
    BimMcpServer server;

    // Initialize
    const auto init = server.HandleJsonLine(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})");
    EXPECT_NE(init.find("spark3d-bim-mcp"), std::string::npos);

    // Notification returns empty string (no stdout pollution)
    EXPECT_TRUE(server.HandleJsonLine(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").empty());

    // List tools
    const auto list = server.HandleJsonLine(R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})");
    EXPECT_NE(list.find("bim_summary"), std::string::npos);
    EXPECT_NE(list.find("bim_autofix_clash"), std::string::npos);
    EXPECT_NE(list.find("bim_export_sheet_svg"), std::string::npos);

    // Summary KPIs
    const auto sum = server.HandleJsonLine(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"bim_summary","arguments":{}}})");
    EXPECT_NE(sum.find("estCoolingLoadBtuHr"), std::string::npos);
    EXPECT_NE(sum.find("windowToWallRatioPct"), std::string::npos);

    // Auto-fix CLASH-1 -> remaining clashes drops to 0!
    const auto fix = server.HandleJsonLine(R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"bim_autofix_clash","arguments":{"clash_id":"CLASH-1"}}})");
    EXPECT_NE(fix.find("Remaining clashes: 0"), std::string::npos);

    // Author a new wall via MCP
    const auto addW = server.HandleJsonLine(R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"bim_add_wall","arguments":{"id":"WALL_AI_1","level_id":"LVL_1","x0":1.0,"y0":8.0,"x1":5.0,"y1":8.0}}})");
    EXPECT_NE(addW.find("Created wall WALL_AI_1"), std::string::npos);
    EXPECT_TRUE(server.Session().Document().FindElement("WALL_AI_1").has_value());

    // Author column, beam, stair via MCP and test undo
    EXPECT_NE(server.HandleJsonLine(R"({"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"bim_add_column","arguments":{"id":"COL_AI","base_level":"LVL_1","top_level":"LVL_3","x":2.0,"y":2.0}}})").find("Created column"), std::string::npos);
    EXPECT_NE(server.HandleJsonLine(R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"bim_add_beam","arguments":{"id":"BM_AI","level_id":"LVL_2","x0":1.0,"y0":2.0,"x1":5.0,"y1":2.0}}})").find("Created beam"), std::string::npos);
    EXPECT_NE(server.HandleJsonLine(R"({"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"bim_add_stair","arguments":{"id":"ST_AI","base_level":"LVL_1","top_level":"LVL_2","min_x":7.0,"min_y":7.0,"steps":10}}})").find("Created stair"), std::string::npos);
    EXPECT_NE(server.HandleJsonLine(R"({"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"bim_undo","arguments":{}}})").find("Undid"), std::string::npos);
    EXPECT_FALSE(server.Session().Document().FindElement("ST_AI").has_value());
}

TEST(BimMcpTest, RejectsMalformedJsonAndUnknownToolCleanly) {
    BimMcpServer server;
    const auto bad = server.HandleJsonLine("{not json");
    EXPECT_NE(bad.find("-32700"), std::string::npos);

    const auto unk = server.HandleJsonLine(R"({"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"nope"}})");
    EXPECT_NE(unk.find("-32601"), std::string::npos);
}

TEST(BimEdgeTest, HandlesMalformedIfcAndEmptyDocumentSafely) {
    const auto bad = IfcDocument::ParseIfc4("GARBAGE DATA");
    EXPECT_FALSE(bad.ok);

    IfcDocument empty("Empty");
    EXPECT_TRUE(empty.DetectClashes().empty());
    EXPECT_TRUE(empty.BuildSchedule().empty());
    EXPECT_FALSE(empty.AutoFixClash("CLASH-1"));
}

} // namespace
} // namespace spark3d::bim
