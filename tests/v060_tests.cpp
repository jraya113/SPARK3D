#include "spark3d/assembly/assembly_engine.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/services/automation/rule_engine.hpp"
#include "spark3d/services/mcp/mcp_server.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <vtkActor.h>
#include <vtkNew.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>

#include <chrono>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using json = nlohmann::json;
using spark3d::assembly::AssemblyEngine;
using spark3d::assembly::Transform3D;
using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::kernel::KernelAdapter;
using spark3d::services::automation::DesignTableRow;
using spark3d::services::automation::RuleEngine;
using spark3d::services::mcp::McpServer;
using spark3d::viewport::ApplyPbrMaterial;
using spark3d::viewport::ConfigureHdriEnvironment;
using spark3d::viewport::EvaluateAssemblyLodParallel;
using spark3d::viewport::FindMaterialPreset;
using spark3d::viewport::GetMaterialPresets;
using spark3d::viewport::InstanceLodInput;
using spark3d::viewport::LightingPreset;
using spark3d::viewport::LodLevel;

namespace {

TEST(V060ScaleAndVizTest, TwoHundredInstanceAssemblyLodAndPbrPresets) {
    const auto t0 = std::chrono::steady_clock::now();

    auto box = KernelAdapter::MakeBox(10.0, 10.0, 10.0);
    ASSERT_TRUE(box.ok);

    AssemblyEngine eng;
    ASSERT_TRUE(eng.RegisterPrototype("PART-200", "Bracket", box.value, "Aluminum", 2700.0).ok);

    constexpr int kInstances = 200;
    std::vector<InstanceLodInput> lodInputs;
    lodInputs.reserve(kInstances);
    for (int i = 0; i < kInstances; ++i) {
        const double x = static_cast<double>(i) * 15.0; // spreads from 0 to 2985 mm
        Transform3D tf;
        tf.translation = {x, 0.0, 0.0};
        const std::string id = "inst_" + std::to_string(i);
        ASSERT_TRUE(eng.PlaceInstance(id, "PART-200", tf, i == 0).ok);
        lodInputs.push_back({id, {x, 0.0, 0.0}, 10.0, 240});
    }

    EXPECT_EQ(eng.PrototypeCount(), 1U);
    EXPECT_EQ(eng.InstanceCount(), static_cast<std::size_t>(kInstances));
    EXPECT_TRUE(eng.VerifySharedXcafPrototype("PART-200"));

    const auto decisions = EvaluateAssemblyLodParallel(lodInputs, {0.0, 0.0, 0.0}, 4);
    const auto t1 = std::chrono::steady_clock::now();
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();

    ASSERT_EQ(decisions.size(), static_cast<std::size_t>(kInstances));
    EXPECT_EQ(decisions[0].level, LodLevel::Full);
    EXPECT_EQ(decisions.back().level, LodLevel::Culled);
    EXPECT_LT(elapsedMs, 5000);

    // PBR material preset library & HDRI environment configuration.
    const auto& presets = GetMaterialPresets();
    ASSERT_GE(presets.size(), 5U);
    const auto* alu = FindMaterialPreset("anodized_aluminum");
    const auto* glass = FindMaterialPreset("glass");
    ASSERT_NE(alu, nullptr);
    ASSERT_NE(glass, nullptr);

    vtkNew<vtkActor> actor;
    ApplyPbrMaterial(actor->GetProperty(), *alu);
    EXPECT_DOUBLE_EQ(actor->GetProperty()->GetMetallic(), alu->metallic);
    EXPECT_DOUBLE_EQ(actor->GetProperty()->GetRoughness(), alu->roughness);

    vtkNew<vtkRenderer> ren;
    ConfigureHdriEnvironment(ren, LightingPreset::StudioNeutral);
    EXPECT_TRUE(ren->GetUseImageBasedLighting());
}

TEST(V060AutomationTest, ThreePointParametricRuleSweepUpdatesGeometryAndMass) {
    DocumentSession session;
    FeatureNode f;
    f.id = "feat_beam";
    f.type = FeatureType::Box;
    f.name = "Beam";
    f.parameters["dx"] = 100.0;
    f.parameters["dy"] = 20.0;
    f.parameters["dz"] = 10.0;
    const auto addRes = session.AddFeature(f);
    ASSERT_TRUE(addRes.ok) << addRes.error;
    ASSERT_FALSE(addRes.affectedBodyIds.empty());
    const std::string bodyId = addRes.affectedBodyIds[0];

    RuleEngine engine;
    std::vector<DesignTableRow> rows = {
        {"thin", {{"dz", 10.0}}},
        {"mid", {{"dz", 15.0}}},
        {"thick", {{"dz", 20.0}}},
    };
    const auto sweep = engine.RunDesignTableSweep(
        session, "feat_beam", bodyId, "dz", rows, 2700.0, 1000.0);

    ASSERT_EQ(sweep.size(), 3U);
    ASSERT_TRUE(sweep[0].ok && sweep[1].ok && sweep[2].ok);
    EXPECT_NEAR(sweep[0].volumeMm3, 20000.0, 1.0);
    EXPECT_NEAR(sweep[1].volumeMm3, 30000.0, 1.0);
    EXPECT_NEAR(sweep[2].volumeMm3, 40000.0, 1.0);
    EXPECT_NEAR(sweep[2].massKg, sweep[0].massKg * 2.0, 1.0e-6);
    // Bending stress drops as 1/h^2: doubling dz from 10->20 cuts stress by 4x.
    EXPECT_NEAR(sweep[0].estimatedMaxStressMPa / sweep[2].estimatedMaxStressMPa, 4.0, 1.0e-4);
}

TEST(V060AutomationTest, EveryVariantIsOneStep) {
    DocumentSession session;
    FeatureNode f;
    f.id = "feat_beam";
    f.type = FeatureType::Box;
    f.parameters = {{"dx", 100.0}, {"dy", 20.0}, {"dz", 10.0}};
    ASSERT_TRUE(session.AddFeature(f).ok);

    RuleEngine engine;
    engine.AddRule({"half", "dy", "dz * 2"});
    const auto sweep = engine.RunDesignTableSweep(session, "feat_beam", "", "dz", {{"large", {{"dx", 50.0}, {"dz", 30.0}}}}, 2700.0, 1000.0);
    ASSERT_EQ(sweep.size(), 1U);
    ASSERT_TRUE(sweep[0].ok) << sweep[0].error;
    EXPECT_NEAR(sweep[0].volumeMm3, 50.0 * 60.0 * 30.0, 1.0);
    EXPECT_DOUBLE_EQ(sweep[0].drivenValue, 30.0);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(session.ListBodies().front().volume, 20000.0, 1.0) << "one undo takes back the whole variant";

    // A variant that does not work changes nothing.
    const auto wrong = engine.RunDesignTableSweep(session, "feat_beam", "", "dz", {{"wrong", {{"dx", 50.0}, {"dz", -1.0}}}}, 2700.0, 1000.0);
    ASSERT_EQ(wrong.size(), 1U);
    EXPECT_FALSE(wrong[0].ok);
    EXPECT_FALSE(wrong[0].error.empty());
    EXPECT_NEAR(session.ListBodies().front().volume, 20000.0, 1.0);
}

TEST(V060McpTradeStudyTest, TradeStudyToolExecutesCleanlyWithZeroStdoutPollution) {
    DocumentSession session;
    FeatureNode f;
    f.id = "feat_beam";
    f.type = FeatureType::Box;
    f.name = "Beam";
    f.parameters["dx"] = 100.0;
    f.parameters["dy"] = 20.0;
    f.parameters["dz"] = 10.0;
    const auto addRes = session.AddFeature(f);
    ASSERT_TRUE(addRes.ok);
    const std::string bodyId = addRes.affectedBodyIds[0];

    McpServer server(session);
    const json req = {
        {"jsonrpc", "2.0"},
        {"id", 42},
        {"method", "tools/call"},
        {"params", {
            {"name", "automation_trade_study"},
            {"arguments", {
                {"feature_id", "feat_beam"},
                {"body_id", bodyId},
                {"param_name", "dz"},
                {"values", {10.0, 15.0, 20.0}},
                {"density_kg_m3", 2700.0},
                {"load_n", 1000.0},
            }},
        }},
    };

    std::istringstream in(req.dump() + "\n");
    std::ostringstream out;
    server.RunStreamLoop(in, out);

    const std::string line = out.str();
    const json resp = json::parse(line);
    EXPECT_EQ(resp["id"], 42);
    ASSERT_TRUE(resp.contains("result"));
    const json payload = json::parse(resp["result"]["content"][0]["text"].get<std::string>());
    EXPECT_FALSE(resp["result"]["isError"].get<bool>());
    ASSERT_EQ(payload["points"].size(), 3U);
    for (const auto& point : payload["points"]) {
        EXPECT_TRUE(point["ok"].get<bool>()) << point.dump();
    }
    EXPECT_NEAR(payload["points"][2]["volumeMm3"].get<double>(), 40000.0, 1.0);
    EXPECT_GT(payload["points"][0]["maxVonMisesMPa"].get<double>(),
              payload["points"][2]["maxVonMisesMPa"].get<double>());
}

} // namespace
