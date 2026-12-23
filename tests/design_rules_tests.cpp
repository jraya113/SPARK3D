// Rules that keep the parameters and features of a part in line with each other.
#include "spark3d/document/design_rules.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"

#include <gtest/gtest.h>

#include <string>

namespace {

using namespace spark3d::document;

/// A block of width x depth x 10 with a chamfer.
class DesignRuleTest : public ::testing::Test {
protected:
    DesignRuleTest() {
        EXPECT_TRUE(session.SetGlobalParameters({{"width", "40"}, {"depth", "20"}, {"half", "depth / 2"}}).ok);
        FeatureNode block;
        block.type = FeatureType::Box;
        block.name = "Block1";
        block.parameters = {{"dx", 40.0}, {"dy", 20.0}, {"dz", 10.0}};
        block.formulas = {{"dx", "width"}, {"dy", "depth"}};
        const auto made = session.AddFeature(block);
        EXPECT_TRUE(made.ok) << made.error;
        body = made.affectedBodyIds.at(0);
        FeatureNode corner;
        corner.type = FeatureType::Chamfer;
        corner.name = "Chamfer1";
        corner.targetBodyId = body;
        corner.targetEdgeIds = {session.ListEdges(body).front().id};
        corner.parameters = {{"distance", 1.0}};
        const auto cut = session.AddFeature(corner);
        EXPECT_TRUE(cut.ok) << cut.error;
        chamfer = cut.affectedFeatureIds.at(0);
    }

    CommandResult Rule(const std::string& text) { return session.SetRules({{"Sizes", text, true}}); }
    double Value(const char* name) const { return session.GetGlobalParameterValue(name).value_or(-1.0); }
    double Volume() const { return session.GetBodyVolume(body).value; }

    DocumentSession session;
    std::string body;
    std::string chamfer;
};

} // namespace

TEST_F(DesignRuleTest, SetsParametersWhenAnotherOneChanges) {
    const auto set = Rule("// deeper when wide\nif (width > 50) { depth := width / 2; } else { depth := 20; }");
    ASSERT_TRUE(set.ok) << set.error;
    EXPECT_EQ(Value("depth"), 20.0);
    const auto changed = session.SetGlobalParameter("width", "100");
    ASSERT_TRUE(changed.ok) << changed.error;
    EXPECT_EQ(Value("depth"), 50.0);
    EXPECT_EQ(Value("half"), 25.0) << "formulas follow";
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.max.y, 50.0, 1e-6);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(Value("depth"), 20.0) << "the rule is part of the same undo step";
    EXPECT_EQ(Value("width"), 40.0);
    // The rule wins over a value that the user types.
    ASSERT_TRUE(session.SetGlobalParameter("depth", "33").ok);
    EXPECT_EQ(Value("depth"), 20.0);
}

TEST_F(DesignRuleTest, SwitchesFeatures) {
    ASSERT_TRUE(Rule("include('chamfer1', width >= 40);").ok);
    EXPECT_FALSE(session.GetFeature(chamfer)->suppressed);
    ASSERT_TRUE(session.SetGlobalParameter("width", "30").ok);
    EXPECT_TRUE(session.GetFeature(chamfer)->suppressed);
    EXPECT_NEAR(Volume(), 6000.0, 1e-6);
    ASSERT_TRUE(session.SetGlobalParameter("width", "40").ok);
    EXPECT_FALSE(session.GetFeature(chamfer)->suppressed);
    // Another command cannot get around the rule.
    ASSERT_TRUE(session.SetSuppressed(chamfer, true).ok);
    EXPECT_FALSE(session.GetFeature(chamfer)->suppressed);
    ASSERT_TRUE(Rule("suppress('Chamfer1');").ok);
    EXPECT_TRUE(session.GetFeature(chamfer)->suppressed);
}

TEST_F(DesignRuleTest, RefusesAndNotes) {
    const auto set = Rule("if (depth < 5) refuse('The depth must be at least 5 mm, not ', depth); note('Area ', width * depth);");
    ASSERT_TRUE(set.ok) << set.error;
    EXPECT_EQ(set.notes, std::vector<std::string>{"Area 800"});
    const auto result = session.SetGlobalParameter("depth", "2.5");
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.error, "Rule Sizes: The depth must be at least 5 mm, not 2.5");
    EXPECT_EQ(Value("depth"), 20.0);
}

TEST_F(DesignRuleTest, SaysWhatIsWrong) {
    const auto expect = [&](const char* text, const char* part) {
        const auto result = Rule(text);
        EXPECT_FALSE(result.ok) << text;
        EXPECT_NE(result.error.find(part), std::string::npos) << result.error;
        EXPECT_TRUE(session.Rules().empty());
    };
    expect("width := 50;\ndepth := hight;", "line 2");
    expect("include('Hole7');", "no feature 'Hole7'");
    expect("while (width > 0) { width + 1; }", "does not end");
    expect("for (var i := 0; i < 900000; i += 1) { for (var k := 0; k < 900000; k += 1) { width; } }", "does not end");
    expect("width := width + 1;", "never agree");
    expect("width := 1 / 0;", "not a number");
    expect("width := -5;", "Block1");
    EXPECT_FALSE(session.SetRules({{"", "", true}}).ok);
    EXPECT_FALSE(session.SetRules({{"a", "", true}, {"A", "", true}}).ok);
    // One that is switched off may be unfinished.
    EXPECT_TRUE(session.SetRules({{"Later", "width := ", false}}).ok);
}

TEST_F(DesignRuleTest, FollowsNewNames) {
    ASSERT_TRUE(Rule("if (width > 50) depth := 7; include('Chamfer1', width < 50);").ok);
    ASSERT_TRUE(session.RenameGlobalParameter("width", "length").ok);
    auto f = *session.GetFeature(chamfer);
    f.name = "Corner";
    const auto renamed = session.UpdateFeature(f);
    ASSERT_TRUE(renamed.ok) << renamed.error;
    EXPECT_EQ(session.Rules().at(0).text, "if (length > 50) depth := 7; include('Corner', length < 50);");
    const auto removed = session.RemoveFeature(chamfer);
    EXPECT_FALSE(removed.ok);
    EXPECT_NE(removed.error.find("Rule Sizes"), std::string::npos) << removed.error;
}

TEST_F(DesignRuleTest, WorksWithConfigurationsAndIsSaved) {
    ASSERT_TRUE(Rule("depth := width / 4; include('Chamfer1', width < 50);").ok);
    ConfigurationTable table;
    table.parameters = {"width"};
    table.rows = {{"Small", {{"width", "40"}}, {}}, {"Large", {{"width", "80"}}, {}}};
    ASSERT_TRUE(session.SetConfigurations(table).ok);
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(ParseDocument(text.value).value).ok);
    EXPECT_EQ(other.Rules(), session.Rules());
    const auto shown = other.ActivateConfiguration("Large");
    ASSERT_TRUE(shown.ok) << shown.error;
    EXPECT_NEAR(other.GetBodyVolume(body).value, 80.0 * 20.0 * 10.0, 1e-6);
}
