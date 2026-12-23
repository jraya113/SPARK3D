// The pins of a cable harness, its wire list and the cable laid flat.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/cut_list.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/route_lines.hpp"
#include "spark3d/document/wire_list.hpp"
#include "spark3d/generators/harness_layout.hpp"
#include "spark3d/generators/harness_plan.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace {

using namespace spark3d;
using namespace spark3d::generators;
using document::SheetCells;
using document::WiresFromSheet;
using Pins = std::vector<std::string>;

/// J1 at the first end with four pins, J2 at the second and J3 at the third.
HarnessPlan Plan() {
    HarnessPlan plan;
    plan.connectors = {{"J1", 0, ConnectorKind::TwoRows, "", {"1", "2", "3", "GND"}},
                       {"J2", 1, ConnectorKind::OneRow, "ABC-2", {"1", "2"}},
                       {"J3", 2, ConnectorKind::None, "", {"A"}}};
    plan.wires = {{"W1", 0, "1", 1, "2", 0.75, "red", "+12V"}, {"W2", 0, "GND", 1, "1", 0.75, "black", "GND"}, {"W3", 0, "2", 2, "A", 0.25, "", ""}};
    return plan;
}
/// A trunk with two branches at its end. The ends are in the order J1, J2, J3.
const std::vector<FrameLine> kLines{{{0, 0, 0}, {300, 0, 0}}, {{300, 0, 0}, {500, 0, 0}}, {{300, 0, 0}, {300, 100, 0}}};

TEST(HarnessPlanTest, PinsAreWrittenShort) {
    EXPECT_EQ(PinsFrom("1-4, GND"), (Pins{"1", "2", "3", "4", "GND"}));
    EXPECT_EQ(PinsFrom(" A1 ;B-2,, 7 "), (Pins{"A1", "B-2", "7"}));
    EXPECT_TRUE(PinsFrom("").empty());
    EXPECT_EQ(PinsFrom("4-1"), (Pins{"4-1"}));
    EXPECT_EQ(PinsFrom("1-2000000000").size(), kMostPins + 1);
    EXPECT_EQ(PinsText({"1", "2", "3", "4", "GND", "7", "8"}), "1-4, GND, 7, 8");
    for (const Pins& pins : {Pins{"1", "2"}, Pins{"3", "2", "1"}, Pins{"A", "1", "2", "3", "B"}}) {
        EXPECT_EQ(PinsFrom(PinsText(pins)), pins);
    }
}

TEST(HarnessPlanTest, ReadsSizesOfWires) {
    EXPECT_NEAR(AreaOfGauge(18), 0.823, 0.001);
    EXPECT_NEAR(AreaOfGauge(-1), 67.4, 0.1); // 2/0
    EXPECT_DOUBLE_EQ(*ReadWireArea("0.75", false), 0.75);
    EXPECT_DOUBLE_EQ(*ReadWireArea("0,75 mm²", true), 0.75);
    EXPECT_NEAR(*ReadWireArea("AWG 18", false), 0.823, 0.001);
    EXPECT_NEAR(*ReadWireArea("18", true), 0.823, 0.001);
    EXPECT_NEAR(*ReadWireArea("2/0 awg", false), 67.4, 0.1);
    for (const char* text : {"", "thick", "-1", "0", "1.2.3"}) {
        EXPECT_FALSE(ReadWireArea(text, false)) << text;
    }
    EXPECT_FALSE(ReadWireArea("18.5", true));
}

TEST(HarnessPlanTest, SaysWhatIsWrong) {
    EXPECT_EQ(ProblemOf(Plan(), 3), std::nullopt);
    const auto problem = [](const auto& change) {
        auto plan = Plan();
        change(plan);
        return ProblemOf(plan, 3).value_or("nothing");
    };
    EXPECT_EQ(problem([](auto& p) { p.wires.clear(); }), "Add at least one wire");
    EXPECT_EQ(problem([](auto& p) { p.connectors[1].name = "J1"; }), "Two connectors have the name J1");
    EXPECT_EQ(problem([](auto& p) { p.connectors[1].end = 3; }), "J2 is at an end that the route does not have");
    EXPECT_EQ(problem([](auto& p) { p.connectors[1].end = 0; }), "J1 and J2 are at the same end");
    EXPECT_EQ(problem([](auto& p) { p.connectors[1].pins = {"1", "1"}; }), "J2 has two pins with the name 1");
    EXPECT_EQ(problem([](auto& p) { p.wires[0].toPin = "9"; }), "J2 has no pin 9 for Wire W1");
    EXPECT_EQ(problem([](auto& p) { p.wires[0].to = 0; p.wires[0].toPin = "3"; }), "Wire W1 starts and ends at J1");
    EXPECT_EQ(problem([](auto& p) { p.wires[0].to = 8; }), "Wire W1 has no connector at one end");
    EXPECT_NE(problem([](auto& p) { p.wires[0].area = 5000.0; }).find("no such size"), std::string::npos);

    EXPECT_TRUE(NotesOn(Plan()).empty());
    auto plan = Plan();
    plan.wires[2].fromPin = "1";
    plan.wires[2].name = "W1";
    EXPECT_EQ(NotesOn(plan), (std::vector<std::string>{"2 wires have the name W1", "J1 pin 1 has 2 wires"}));
}

TEST(HarnessPlanTest, ConnectorsHaveRoomForAllPins) {
    HarnessSpec spec;
    UsePlan(Plan(), spec);
    const auto made = MakeHarness(kLines, spec);
    ASSERT_TRUE(made) << made.error;
    ASSERT_EQ(made.value.connectors.size(), 2U);
    EXPECT_EQ(made.value.connectors[0].spec.wires, 4) << "three wires, but four pins";
    EXPECT_EQ(made.value.connectors[1].spec.wires, 2);

    // The same without shapes
    const auto described = DescribeHarness(kLines, spec);
    ASSERT_TRUE(described) << described.error;
    EXPECT_EQ(described.value.wireLengths, made.value.wireLengths);
    EXPECT_DOUBLE_EQ(described.value.thickest, made.value.thickest);
    EXPECT_EQ(described.value.connectors.size(), 2U);
    EXPECT_TRUE(described.value.shape.IsNull());
}

TEST(HarnessPlanTest, APlanForTheSimpleInputsMakesTheSameCable) {
    HarnessSpec spec;
    spec.wires = {{0, 1, 0.5}, {2, 0, 2.5}};
    spec.connectors = {ConnectorKind::Round};
    const auto plan = PlanFor(spec, 3);
    EXPECT_EQ(ProblemOf(plan, 3), std::nullopt);
    ASSERT_EQ(plan.connectors.size(), 3U);
    EXPECT_EQ(plan.connectors[0].pins, (Pins{"1", "2"}));
    EXPECT_EQ(plan.wires[1].toPin, "2");
    HarnessSpec again;
    UsePlan(plan, again);
    const auto a = DescribeHarness(kLines, spec);
    const auto b = DescribeHarness(kLines, again);
    ASSERT_TRUE(a && b);
    EXPECT_EQ(a.value.wireLengths, b.value.wireLengths);
    EXPECT_EQ(a.value.connectors.size(), b.value.connectors.size());
}

TEST(HarnessLayoutTest, KeepsAllLengths) {
    HarnessSpec spec;
    UsePlan(Plan(), spec);
    const auto harness = DescribeHarness(kLines, spec);
    ASSERT_TRUE(harness) << harness.error;
    const auto flat = LayFlat(harness.value.runs);
    ASSERT_TRUE(flat) << flat.error;
    ASSERT_EQ(flat.value.runs.size(), 3U);
    ASSERT_EQ(flat.value.ends.size(), 3U);
    for (const auto& run : flat.value.runs) {
        EXPECT_NEAR(std::hypot(run.to.u - run.from.u, run.to.v - run.from.v), run.length, 1.0e-6);
    }
    EXPECT_NEAR(flat.value.high.u - flat.value.low.u, 500.0, 1.0e-6) << "the longest way lies level";
    EXPECT_GT(flat.value.high.v - flat.value.low.v, 50.0);
    const auto trunk = std::max_element(flat.value.runs.begin(), flat.value.runs.end(), [](const auto& a, const auto& b) { return a.wires.size() < b.wires.size(); });
    EXPECT_NEAR(trunk->length, 300.0, 1.0e-6);
    EXPECT_EQ(trunk->wires.size(), 3U);
}

TEST(HarnessLayoutTest, ARingIsRefused) {
    const std::vector<HarnessRun> ring{{0, 1, 0, -1, 100, 3, {0}}, {1, 2, -1, -1, 50, 3, {0}}, {2, 3, -1, -1, 50, 3, {0}}, {3, 1, -1, -1, 50, 3, {0}}};
    const auto flat = LayFlat(ring);
    ASSERT_FALSE(flat);
    EXPECT_NE(flat.error.find("ring"), std::string::npos);
    EXPECT_TRUE(LayFlat({ring.begin(), ring.end() - 1}));
}

TEST(WireListTest, ReadsSeparateColumns) {
    const SheetCells cells{{{"Harness 7"},
                            {"Wire", "From", "From pin", "To", "To pin", "AWG", "Colour", "Net"},
                            {"1", "X1", "1", "X2", "4", "18", "red", "+12V"},
                            {},
                            {"", "x1", "2", "X3", "1", "", "", ""}}};
    const auto list = WiresFromSheet(cells, {}, 3);
    ASSERT_TRUE(list) << list.error;
    const auto& plan = list.value.plan;
    ASSERT_EQ(plan.connectors.size(), 3U);
    EXPECT_EQ(plan.connectors[1].pins, (Pins{"1", "2", "3", "4"})) << "the numbers below the highest are pins too";
    EXPECT_EQ(plan.connectors[2].end, 2);
    ASSERT_EQ(plan.wires.size(), 2U);
    EXPECT_NEAR(plan.wires[0].area, 0.823, 0.001);
    EXPECT_EQ(plan.wires[0].signal, "+12V");
    EXPECT_EQ(plan.wires[1].name, "W2");
    EXPECT_EQ(plan.wires[1].from, 0) << "small and capital letters are the same";
    EXPECT_EQ(list.value.notes.size(), 2U) << "where the connectors are, and a wire without a size";
}

TEST(WireListTest, ReadsPinsBehindAPoint) {
    const auto list = WiresFromSheet({{{"From", "To", "Size (mm2)"}, {"J1.A", "J2:3", "0.5"}}}, {}, 2);
    ASSERT_TRUE(list) << list.error;
    EXPECT_EQ(list.value.plan.wires[0].fromPin, "A");
    EXPECT_EQ(list.value.plan.wires[0].toPin, "3");
}

TEST(WireListTest, KnownConnectorsStayWhereTheyAre) {
    // J2 and J3 are not in the list. One of them has to make room for the new one.
    const auto list = WiresFromSheet({{{"From", "To"}, {"J1.1", "J9.1"}}}, Plan(), 3);
    ASSERT_TRUE(list) << list.error;
    const auto& plan = list.value.plan;
    ASSERT_EQ(plan.connectors.size(), 3U);
    EXPECT_EQ(plan.connectors[0], Plan().connectors[0]);
    EXPECT_EQ(plan.connectors[1], Plan().connectors[2]);
    EXPECT_EQ(plan.connectors[2].name, "J9");
    EXPECT_EQ(plan.connectors[2].end, 1);
    EXPECT_EQ(plan.wires[0].to, 2);
}

TEST(WireListTest, SaysWhatIsWrong) {
    const auto error = [](std::vector<std::vector<std::string>> rows, int ends = 2) { return WiresFromSheet({std::move(rows)}, {}, ends).error; };
    EXPECT_NE(error({{"a", "b"}}).find("name the columns"), std::string::npos);
    EXPECT_EQ(error({{"From", "To"}}), "The list has no wires");
    EXPECT_EQ(error({{"From", "To"}, {"J1", "J2.1"}}), "Row 2: 'J1' has no pin. Write it as J1.3, or add columns for the pins");
    EXPECT_EQ(error({{"From", "From pin", "To", "To pin"}, {"J1", "", "J2", "1"}}), "Row 2: a pin of J1 is missing");
    EXPECT_NE(error({{"From", "To", "Size"}, {"J1.1", "J2.1", "big"}}).find("Row 2: 'big' is no size"), std::string::npos);
    EXPECT_NE(error({{"From", "To"}, {"J1.1", "J2.1"}, {"J1.2", "J3.1"}}).find("3 connectors, but the route has 2 ends"), std::string::npos);
}

TEST(WireListTest, FilesComeBackTheSame) {
    const auto folder = std::filesystem::temp_directory_path() / "spark3d_wire_list_test";
    std::filesystem::create_directories(folder);
    std::vector<const char*> names{"wires.csv"};
    if (document::CanUseExcelFiles()) {
        names.push_back("wires.xlsx");
    }
    for (const char* name : names) {
        for (const auto& lengths : {std::vector<double>{}, std::vector<double>{500.0, 500.0, 400.04}}) {
            const auto saved = document::WriteWireList(Plan(), lengths, folder / name);
            ASSERT_TRUE(saved) << saved.error;
            const auto read = document::ReadWireList(folder / name, Plan(), 3);
            ASSERT_TRUE(read) << name << ": " << read.error;
            EXPECT_EQ(read.value.plan, Plan()) << name;
            EXPECT_TRUE(read.value.notes.empty());
        }
    }
    EXPECT_FALSE(document::ReadWireList(folder / "missing.csv", {}, 2));
    std::filesystem::remove_all(folder);
}

class HarnessPlanFeatureTest : public tests::SketchModelTest {
protected:
    /// A cable with two ends.
    document::FeatureNode Cable(const std::string& sketch) {
        document::FeatureNode f;
        f.type = document::FeatureType::Harness;
        f.name = "Harness";
        f.referenceFeatureIds = {sketch};
        auto plan = Plan();
        plan.connectors.pop_back();
        plan.wires.pop_back();
        f.harness = std::make_shared<const HarnessPlan>(std::move(plan));
        return f;
    }
};

TEST_F(HarnessPlanFeatureTest, NamesTheConnectorsAndIsSaved) {
    const auto id = Add(Cable(Sketch(tests::Drawing().Chain({{0, 0}, {300, 0}, {300, 200}}, false))));
    ASSERT_EQ(session.ListBodies().size(), 3U);
    EXPECT_EQ(session.ListBodies()[1].name, "J1 Connector 2 x 2, 2.54 mm");
    EXPECT_EQ(session.ListBodies()[2].name, "J2 ABC-2");
    const auto wires = document::HarnessWires(session);
    ASSERT_EQ(wires.size(), 2U);
    EXPECT_EQ(wires[1].label, "W2, J1.GND to J2.1");
    const auto rows = document::CutListOf(session);
    EXPECT_TRUE(std::any_of(rows.begin(), rows.end(), [](const auto& row) { return row.name == "ABC-2"; }));

    const auto text = document::SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto read = document::ParseDocument(text.value);
    ASSERT_TRUE(read) << read.error;
    document::DocumentSession other;
    ASSERT_TRUE(other.LoadState(read.value).ok);
    const auto f = other.GetFeature(id);
    ASSERT_TRUE(f && f->harness);
    EXPECT_EQ(*f->harness, *session.GetFeature(id)->harness);
    EXPECT_EQ(other.ListBodies()[2].name, "J2 ABC-2");
}

TEST_F(HarnessPlanFeatureTest, RefusesAPlanThatDoesNotFitTheRoute) {
    auto f = Cable(Sketch(tests::Drawing().Chain({{0, 0}, {300, 0}}, false)));
    f.harness = std::make_shared<const HarnessPlan>(Plan());
    const auto result = session.AddFeature(f);
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.error.find("J3 is at an end"), std::string::npos) << result.error;
}

} // namespace
