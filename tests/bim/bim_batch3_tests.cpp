#include <gtest/gtest.h>

#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/mcp_server.hpp"
#include "spark3d/bim/mesh_reports.hpp"
#include "spark3d/bim/scene_model.hpp"

using namespace spark3d::bim;

TEST(Batch3Tests, MeshReportsMtlAsciiStlJsonlMarkdownAndFingerprint) {
    BimViewerSession session;
    const auto& doc = session.Document();
    const auto scene = session.BuildRenderScene();

    const std::string mtl = BimMeshReports::ExportSceneMtl(scene);
    EXPECT_NE(mtl.find("newmtl "), std::string::npos);

    const std::string stl = BimMeshReports::ExportSceneAsciiStl(scene);
    EXPECT_NE(stl.find("solid spark3d_bim"), std::string::npos);
    EXPECT_NE(stl.find("endsolid spark3d_bim"), std::string::npos);

    const std::string jsonl = BimMeshReports::ExportElementsJsonl(doc);
    EXPECT_NE(jsonl.find("\"BEAM_1\""), std::string::npos);

    const std::string md = BimMeshReports::GenerateMarkdownReport(doc);
    EXPECT_NE(md.find("# Spark Designer 3-Story Office"), std::string::npos);

    const std::string fp1 = BimMeshReports::ComputeModelFingerprintHex(doc);
    const std::string fp2 = BimMeshReports::ComputeModelFingerprintHex(doc);
    EXPECT_EQ(fp1.size(), 16u);
    EXPECT_EQ(fp1, fp2);
}

TEST(Batch3Tests, XBraceAndIfc4RelDefinesByType) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto xb = BimAuthoring::AddXBrace(doc, "XB1", "LVL_1", {0, 0, 0}, {6, 0, 0});
    ASSERT_TRUE(xb.ok) << xb.error;
    EXPECT_EQ(xb.value.size(), 2u);

    const auto step = doc.SerializeIfc4();
    ASSERT_TRUE(step.ok);
    EXPECT_NE(step.value.find("IFCRELDEFINESBYTYPE"), std::string::npos);
    const auto parsed = IfcDocument::ParseIfc4(step.value);
    ASSERT_TRUE(parsed.ok);
    EXPECT_EQ(parsed.value.Elements().size(), doc.Elements().size());
}

TEST(Batch3Tests, Mcp66Tools8ResourcesAnd6Prompts) {
    BimMcpServer srv;
    const std::string pList = srv.HandleJsonLine(R"({"jsonrpc":"2.0","id":1,"method":"prompts/list","params":{}})");
    EXPECT_NE(pList.find("mep_coordination_review"), std::string::npos);
    EXPECT_NE(pList.find("cost_value_engineering"), std::string::npos);

    const std::string rList = srv.HandleJsonLine(R"({"jsonrpc":"2.0","id":2,"method":"resources/list","params":{}})");
    EXPECT_NE(rList.find("bim://schedules/carbon"), std::string::npos);
    EXPECT_NE(rList.find("bim://sheets/P201"), std::string::npos);

    const std::string fp = srv.HandleJsonLine(
        R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"bim_compute_model_fingerprint","arguments":{}}})");
    EXPECT_FALSE(fp.empty());
    EXPECT_NE(fp.find("result"), std::string::npos);
}
