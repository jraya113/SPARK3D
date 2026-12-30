// Comparing versions, the cost of a part, and the checks of a company.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/model_checks.hpp"
#include "spark3d/document/part_cost.hpp"
#include "spark3d/document/version_compare.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace spark3d::tests {
namespace {

class ModelReviewTest : public SketchModelTest {
protected:
    void Drill(const std::string& body, double x, double y, double radius, double bottom = -5, double height = 200) {
        FeatureNode rod;
        rod.type = FeatureType::Cylinder;
        rod.origin = {x, y, bottom};
        rod.parameters = {{"radius", radius}, {"height", height}};
        const auto added = session.AddFeature(rod);
        ASSERT_TRUE(added.ok) << added.error;
        Cut(body, added.affectedBodyIds.at(0));
    }
    void Cut(const std::string& body, const std::string& tool) {
        FeatureNode cut;
        cut.type = FeatureType::CombineBodies;
        cut.targetBodyId = body;
        cut.toolBodyIds = {tool};
        cut.booleanOp = BooleanOp::Cut;
        Add(cut);
    }
    std::vector<CheckFinding> Run(CheckKind kind, double value, const std::string& text = {}) {
        CheckSources sources;
        sources.materialOf = [this](const std::string&) { return material; };
        sources.densityOf = [](const std::string&) { return 1000.0; };
        return RunChecks(session, {{kind, value, text, {}}}, sources);
    }
    static const CostLine* Line(const CostEstimate& cost, CostLine::Kind kind) {
        const auto found = std::find_if(cost.lines.begin(), cost.lines.end(), [kind](const auto& line) { return line.kind == kind; });
        return found == cost.lines.end() ? nullptr : &*found;
    }
    std::string material;
};

TEST_F(ModelReviewTest, TheSameModelHasNoChanges) {
    Box(60, 40, 20);
    const auto copy = session.Copy();
    const auto changes = CompareVersions(*copy, session);
    EXPECT_TRUE(changes.IsSame());
    ASSERT_EQ(changes.bodies.size(), 1U);
    EXPECT_EQ(changes.bodies[0].kind, BodyChange::Kind::Same);
}

TEST_F(ModelReviewTest, ChangedSizesAreWrittenInInches) {
    Box(25.4, 40, 20);
    ASSERT_TRUE(session.SetGlobalParameter("depth", "25.4").ok);
    const auto older = session.Copy();
    auto box = session.ListFeatures().front();
    box.parameters["dx"] = 50.8;
    ASSERT_TRUE(session.UpdateFeature(box).ok);
    ASSERT_TRUE(session.SetGlobalParameter("depth", "12.7").ok);
    const auto texts = [](const VersionChanges& changes) {
        std::map<std::string, std::string> out;
        for (const auto& value : changes.values) {
            out[value.value.empty() ? value.what : value.value] = value.before + " to " + value.after;
        }
        return out;
    };
    EXPECT_EQ(texts(CompareVersions(*older, session, LengthUnit::Inch)), (std::map<std::string, std::string>{{"depth", "1 in to 0.5 in"}, {"dx", "1 in to 2 in"}}));
    EXPECT_EQ(texts(CompareVersions(*older, session)), (std::map<std::string, std::string>{{"depth", "25.4 to 12.7"}, {"dx", "25.4 to 50.8"}}));
}

TEST_F(ModelReviewTest, ChangedSizesAndBodiesAreFound) {
    const auto block = Box(60, 40, 20);
    const auto gone = Box(5, 5, 5, {200, 0, 0});
    ASSERT_TRUE(session.SetGlobalParameters({{"depth", "40"}, {"old", "1"}}).ok);
    const auto older = session.Copy();
    const auto features = session.ListFeatures();
    auto higher = features[0];
    higher.parameters["dz"] = 25;
    ASSERT_TRUE(session.UpdateFeature(higher).ok);
    ASSERT_TRUE(session.RemoveFeature(features[1].id).ok);
    ASSERT_TRUE(session.SetGlobalParameters({{"depth", "45"}, {"fresh", "2"}}).ok);
    ASSERT_TRUE(session.RemoveGlobalParameter("old").ok);
    const auto added = Box(10, 10, 10, {-100, 0, 0});
    Drill(block, 20, 20, 5);

    const auto changes = CompareVersions(*older, session);
    EXPECT_FALSE(changes.IsSame());
    std::map<std::string, BodyChange::Kind> kinds;
    for (const auto& body : changes.bodies) {
        kinds[body.body] = body.kind;
    }
    EXPECT_EQ(kinds, (std::map<std::string, BodyChange::Kind>{{block, BodyChange::Kind::Changed}, {added, BodyChange::Kind::Added}, {gone, BodyChange::Kind::Removed}}));
    const double hole = kPi * 25.0;
    EXPECT_NEAR(changes.added, 5 * (2400 - hole) + 1000, 1.0);
    EXPECT_NEAR(changes.removed, 20 * hole + 125, 1.0);

    const auto find = [&](const std::string& what, const std::string& value) {
        const auto found = std::find_if(changes.values.begin(), changes.values.end(), [&](const auto& v) { return v.what == what && v.value == value; });
        return found == changes.values.end() ? std::pair<std::string, std::string>{"-", "-"} : std::pair{found->before, found->after};
    };
    EXPECT_EQ(find("depth", ""), (std::pair<std::string, std::string>{"40", "45"}));
    EXPECT_EQ(find("old", ""), (std::pair<std::string, std::string>{"1", ""}));
    EXPECT_EQ(find("fresh", ""), (std::pair<std::string, std::string>{"", "2"}));
    EXPECT_EQ(find(features[0].name.empty() ? FeatureTypeName(FeatureType::Box) : features[0].name, "dz"), (std::pair<std::string, std::string>{"20", "25"}));

    // The other way round, what was added is taken away.
    const auto back = CompareVersions(session, *older);
    EXPECT_NEAR(back.added, changes.removed, 1.0);
    EXPECT_NEAR(back.removed, changes.added, 1.0);
}

TEST_F(ModelReviewTest, AnImportedFileHasNoHistoryToCompare) {
    const auto block = Box(60, 40, 20);
    DocumentSession other;
    FeatureNode import;
    import.type = FeatureType::Box;
    import.origin = {1, 0, 0};
    import.parameters = {{"dx", 60}, {"dy", 40}, {"dz", 20}};
    import.name = "From elsewhere";
    import.id = "import-1";
    ASSERT_TRUE(other.AddFeature(import).ok);
    const auto changes = CompareVersions(other, session);
    ASSERT_EQ(changes.bodies.size(), 1U) << "a body that moved a little is still the same one";
    EXPECT_EQ(changes.bodies[0].body, block);
    EXPECT_NEAR(changes.added, 800, 0.5);
    EXPECT_NEAR(changes.removed, 800, 0.5);
}

TEST_F(ModelReviewTest, MillingCostsMaterialTimeAndSetup) {
    const auto block = Box(96, 46, 16);
    Drill(block, 20, 20, 5);
    Drill(block, 60, 20, 5);
    ShopRates rates;
    rates.materialPerKg = 10;
    rates.hour = 60;
    rates.setupMinutes = 30;
    const auto one = EstimateCost(session, block, MakingWay::Milling, rates, 2700, 1);
    ASSERT_TRUE(one) << one.error;
    EXPECT_NEAR(one.value.stockKg, 100 * 50 * 20 * 2.7e-6, 1e-9);
    EXPECT_NEAR(Line(one.value, CostLine::Kind::Material)->cost, 2.7, 1e-6);
    const auto* holes = Line(one.value, CostLine::Kind::Holes);
    ASSERT_NE(holes, nullptr);
    EXPECT_DOUBLE_EQ(holes->amount, 2.0);
    EXPECT_NEAR(holes->minutes, 2 * 25 / 60.0, 1e-9);
    EXPECT_NEAR(Line(one.value, CostLine::Kind::Removal)->amount, (100000.0 - 96 * 46 * 16) / 1000.0, 0.01) << "holes are drilled, not milled";
    double sum = 0.0;
    for (const auto& line : one.value.lines) {
        sum += line.cost;
    }
    EXPECT_NEAR(one.value.each, sum, 1e-9);
    // A batch shares the setup.
    const auto many = EstimateCost(session, block, MakingWay::Milling, rates, 2700, 10);
    const double setup = Line(one.value, CostLine::Kind::Setup)->cost;
    EXPECT_NEAR(one.value.each - many.value.each, 0.9 * setup, 1e-9);
    EXPECT_NEAR(many.value.all, 10 * many.value.each, 1e-9);
    rates.extra = 20;
    EXPECT_NEAR(EstimateCost(session, block, MakingWay::Milling, rates, 2700, 1).value.each, 1.2 * one.value.each, 1e-9);
}

TEST_F(ModelReviewTest, TheWayFollowsTheShape) {
    EXPECT_EQ(LikelyWay(session, Box(60, 40, 20)), MakingWay::Milling);
    FeatureNode rod;
    rod.type = FeatureType::Cylinder;
    rod.origin = {200, 0, 0};
    rod.parameters = {{"radius", 10}, {"height", 80}};
    const auto round = session.AddFeature(rod).affectedBodyIds.at(0);
    EXPECT_EQ(LikelyWay(session, round), MakingWay::Turning);
    const auto turned = EstimateCost(session, round, MakingWay::Turning, {}, 7850, 1);
    ASSERT_TRUE(turned) << turned.error;
    EXPECT_NEAR(turned.value.stockKg, kPi * 144 * 84 * 7.85e-6, 1e-6);
    FeatureNode sheet;
    sheet.type = FeatureType::SheetMetalFace;
    sheet.origin = {0, 300, 0};
    sheet.parameters = {{"width", 100}, {"length", 50}, {"thickness", 2}};
    const auto flat = session.AddFeature(sheet).affectedBodyIds.at(0);
    EXPECT_EQ(LikelyWay(session, flat), MakingWay::Sheet);
    const auto cut = EstimateCost(session, flat, MakingWay::Sheet, {}, 7850, 1);
    ASSERT_TRUE(cut) << cut.error;
    EXPECT_NEAR(Line(cut.value, CostLine::Kind::Cutting)->amount, 300, 0.01);
    EXPECT_EQ(Line(cut.value, CostLine::Kind::Bending), nullptr);
}

TEST_F(ModelReviewTest, PrintingFillsTheInsideOnlyInPart) {
    const auto block = Box(50, 50, 50);
    ShopRates rates;
    rates.infill = 1.0;
    const auto full = EstimateCost(session, block, MakingWay::Printing, rates, 1240, 1);
    ASSERT_TRUE(full);
    EXPECT_NEAR(full.value.stockKg, 0.155, 1e-6);
    rates.infill = 0.2;
    const auto light = EstimateCost(session, block, MakingWay::Printing, rates, 1240, 1);
    EXPECT_NEAR(light.value.stockKg, (15000 + 0.2 * 110000) * 1.24e-6, 1e-6);
    EXPECT_FALSE(EstimateCost(session, block, MakingWay::Printing, rates, 1240, 0));
    EXPECT_FALSE(EstimateCost(session, "nothing", MakingWay::Printing, rates, 1240, 1));
    EXPECT_FALSE(EstimateCost(session, block, MakingWay::Sheet, rates, 1240, 1));
}

TEST_F(ModelReviewTest, HolesAreChecked) {
    const auto block = Box(60, 40, 20);
    Drill(block, 10, 20, 5);
    Drill(block, 30, 20, 0.75);
    EXPECT_TRUE(Run(CheckKind::HoleSizes, 0, "1.5, 3.3, 10").empty());
    const auto odd = Run(CheckKind::HoleSizes, 0, "3 4 10");
    ASSERT_EQ(odd.size(), 1U);
    EXPECT_EQ(odd[0].bodyId, block);
    EXPECT_FALSE(odd[0].faceIds.empty());
    EXPECT_NE(odd[0].text.find("1.5 mm"), std::string::npos) << odd[0].text;
    EXPECT_EQ(Run(CheckKind::LeastHole, 2).size(), 1U);
    EXPECT_TRUE(Run(CheckKind::LeastHole, 1.5).empty());
    EXPECT_EQ(Run(CheckKind::DeepestHole, 10).size(), 1U) << "20 deep and 1.5 wide";
    EXPECT_TRUE(Run(CheckKind::DeepestHole, 14).empty());
}

TEST_F(ModelReviewTest, SharpPocketsAreFound) {
    const auto block = Box(60, 40, 20);
    EXPECT_TRUE(Run(CheckKind::InnerRadius, 1).empty());
    const auto pocket = Box(20, 20, 20, {20, 10, 10});
    Cut(block, pocket);
    const auto found = Run(CheckKind::InnerRadius, 1);
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].edgeIds.size(), 4U) << "the edges that go up, not those of the floor";
}

TEST_F(ModelReviewTest, PartsThatTouchAlongALineAreNotHealthy) {
    const auto block = Box(20, 20, 10);
    Cut(block, Box(10, 10, 10, {10, 0, 0}));
    Box(10, 10, 10, {20, 20, 0});
    EXPECT_TRUE(Run(CheckKind::Healthy, 0).empty()) << "separate bodies may touch";
    Cut(block, Box(10, 10, 10, {0, 10, 0}));
    const auto found = Run(CheckKind::Healthy, 0);
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].bodyId, block);
    EXPECT_NE(found[0].text.find("along a line"), std::string::npos);
}

TEST_F(ModelReviewTest, SizesMassMaterialAndPropertiesAreChecked) {
    const auto block = Box(60, 40, 20);
    EXPECT_TRUE(Run(CheckKind::Healthy, 0).empty());
    EXPECT_TRUE(Run(CheckKind::Closed, 0).empty());
    EXPECT_TRUE(Run(CheckKind::FitsInto, 0, "20 x 60 x 40").empty()) << "it may be turned";
    EXPECT_EQ(Run(CheckKind::FitsInto, 0, "50 x 50 x 50").size(), 1U);
    EXPECT_EQ(Run(CheckKind::FitsInto, 0, "50").size(), 1U) << "says how to write it";
    EXPECT_EQ(Run(CheckKind::MostMass, 0.04).size(), 1U);
    EXPECT_TRUE(Run(CheckKind::MostMass, 0.05).empty());
    EXPECT_EQ(Run(CheckKind::HasMaterial, 0).size(), 1U);
    material = "Steel";
    EXPECT_TRUE(Run(CheckKind::HasMaterial, 0).empty());
    EXPECT_EQ(Run(CheckKind::HasProperty, 0, "Part number").size(), 1U);
    ASSERT_TRUE(session.SetGlobalParameters({{"width", "60"}, {"depth", "40"}}).ok);
    EXPECT_TRUE(Run(CheckKind::Formula, 0, "width > depth").empty());
    EXPECT_EQ(Run(CheckKind::Formula, 0, "width > 2 * depth").size(), 1U);
    EXPECT_EQ(Run(CheckKind::Formula, 0, "width >").size(), 1U) << "a mistake in it is reported too";
}

TEST_F(ModelReviewTest, ChecksAreKeptAsText) {
    std::vector<ModelCheck> checks = UsualChecks();
    checks.push_back({CheckKind::HoleSizes, 0, "3 4.2", "Only our \"drills\"", false, false});
    const auto back = ParseChecks(SerializeChecks(checks));
    ASSERT_TRUE(back) << back.error;
    EXPECT_EQ(back.value, checks);
    for (const char* bad : {"", "{}", "[]", "3", R"({"format":"spark3d-checks","version":9,"checks":[]})", R"({"format":"spark3d-checks","version":1,"checks":[{"kind":"nonsense"}]})",
                            R"({"format":"spark3d-checks","version":1,"checks":[{"kind":3}]})", R"({"format":"spark3d-checks","version":1})"}) {
        EXPECT_FALSE(ParseChecks(bad)) << bad;
    }
    // One that is off says nothing, and a text of one's own replaces the usual one.
    Drill(Box(60, 40, 20), 10, 10, 5);
    EXPECT_TRUE(RunChecks(session, {checks.back()}, {}).empty());
    checks.back().isOn = true;
    const auto found = RunChecks(session, {checks.back()}, {});
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].text, "Only our \"drills\"");
}

} // namespace
} // namespace spark3d::tests
