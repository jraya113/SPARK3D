#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/machining/job.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

namespace {

using namespace spark3d;
using namespace spark3d::machining;
using kernel::KernelAdapter;

/// A block of 50 x 40 x 15 mm at (100, 200, 300) with a step on top and a pocket below
kernel::Shape Block() {
    const auto cut = [](const kernel::Shape& body, const kernel::Shape& tool) {
        const auto made = KernelAdapter::Boolean(body, tool, kernel::BooleanOp::Cut);
        EXPECT_TRUE(made) << made.error;
        return made.value;
    };
    auto body = KernelAdapter::MakeBox(50, 40, 15, {100, 200, 300}).value;
    body = cut(body, KernelAdapter::MakeBox(20, 40, 6, {130, 200, 309}).value);
    return cut(body, KernelAdapter::MakeBox(24, 20, 5, {110, 210, 300}).value);
}

kernel::Triangles MeshOfBlock(const std::string& id) {
    return id == "body" ? kernel::MeshFromShape(Block(), 0.01).value : kernel::Triangles{};
}

MachiningPlan PlanFor(PartSide side) {
    MachiningPlan plan;
    plan.mill = {StarterSetup("body")};
    plan.mill[0].side = side;
    plan.mill[0].tools[0].cutLength = 60.0;
    plan.mill[0].tools[0].reach = 70.0;
    plan.mill[0].tools[1].cutLength = 60.0;
    plan.mill[0].tools[1].reach = 70.0;
    plan.mill[0].operations[1].stepdown = 1.0;
    plan.mill[0].operations[2].stepover = 0.8;
    return plan;
}

void ExpectClean(const MillResult& result) {
    EXPECT_EQ(result.problem, "");
    for (std::size_t i = 0; i < std::min<std::size_t>(result.review.issues.size(), 4); ++i) {
        ADD_FAILURE() << result.review.issues[i].line << ": " << result.review.issues[i].message;
    }
}

TEST(MachiningJob, MillsFromEachSide) {
    for (const auto side : {PartSide::Top, PartSide::Bottom, PartSide::Front, PartSide::Back, PartSide::Left, PartSide::Right}) {
        SCOPED_TRACE(static_cast<int>(side));
        auto plan = PlanFor(side);
        plan.mill[0].operations.resize(1);
        const auto result = RunMill(plan, 0, MeshOfBlock);
        ExpectClean(result);
        ASSERT_EQ(result.files.size(), 1U);
        // The zero point is the corner of the block on the side of the tool
        const auto zero = result.frame.ToModel({0.0, 0.0, 0.0});
        const auto back = result.frame.ToProgram(zero);
        EXPECT_NEAR(std::hypot(back.x, back.y, back.z), 0.0, 1e-9);
        EXPECT_NEAR(result.frame.z.z, side == PartSide::Top ? 1.0 : side == PartSide::Bottom ? -1.0 : 0.0, 1e-9);
        const auto in = result.frame.ToModel({2.5, 2.5, -2.0}); // Just inside the part
        EXPECT_NEAR(std::clamp(in.x, 100.0, 150.0), in.x, 1e-9);
        EXPECT_NEAR(std::clamp(in.y, 200.0, 240.0), in.y, 1e-9);
        EXPECT_NEAR(std::clamp(in.z, 300.0, 315.0), in.z, 1e-9);
    }
}

TEST(MachiningJob, TurnsTheBlockOverForTheOtherSide) {
    auto plan = PlanFor(PartSide::Top);
    plan.mill[0].marginBelow = 2.0;
    plan.mill[0].zeroX = ZeroAt::Middle;
    plan.mill[0].zeroY = ZeroAt::High;
    plan.mill.push_back(PlanFor(PartSide::Bottom).mill[0]);
    plan.mill[1].goesOn = true;
    plan.mill[1].zeroOnTop = false;
    const auto first = RunMill(plan, 0, MeshOfBlock);
    const auto both = RunMill(plan, 1, MeshOfBlock);
    ExpectClean(first);
    ExpectClean(both);
    EXPECT_NEAR(both.before.Volume(), first.review.stock.Volume(), 1.0);
    // From both sides, only the round corners that the tools leave are too much
    const double volume = KernelAdapter::ComputeVolume(Block()).value;
    EXPECT_NEAR(both.review.stock.Volume(), volume, volume * 0.01);
    EXPECT_GT(both.review.stock.Volume(), volume - 15.0);
}

TEST(MachiningJob, StopsAtTheChosenDepth) {
    auto plan = PlanFor(PartSide::Top);
    plan.mill[0].operations.resize(1);
    plan.mill[0].depth = 5.0;
    const auto result = RunMill(plan, 0, MeshOfBlock);
    ExpectClean(result);
    EXPECT_NEAR(*std::min_element(result.review.stock.top.begin(), result.review.stock.top.end()), -6.0, 1e-3);
}

TEST(MachiningJob, SaysWhatIsWrong) {
    auto plan = PlanFor(PartSide::Top);
    EXPECT_NE(RunMill(plan, 3, MeshOfBlock).problem, "");
    plan.mill[0].goesOn = true;
    EXPECT_NE(RunMill(plan, 0, MeshOfBlock).problem, "");
    plan.mill[0].goesOn = false;
    plan.mill[0].margin = -1.0;
    EXPECT_NE(RunMill(plan, 0, MeshOfBlock).problem, "");
    plan.mill[0].margin = 1.0;
    plan.mill[0].bodyId = "gone";
    EXPECT_NE(RunMill(plan, 0, MeshOfBlock).problem, "");
    plan = PlanFor(PartSide::Top);
    plan.mill[0].tools[1].number = 1;
    EXPECT_NE(RunMill(plan, 0, MeshOfBlock).problem, "");
}

TEST(MachiningJob, ShortToolsKeepTheirHolderOutOfTheBlock) {
    for (const double reach : {5.0, 9.0, 14.0}) {
        auto plan = PlanFor(PartSide::Top);
        plan.mill[0].tools[0].cutLength = plan.mill[0].tools[1].cutLength = 4.0;
        plan.mill[0].tools[0].reach = plan.mill[0].tools[1].reach = reach;
        const auto result = RunMill(plan, 0, MeshOfBlock);
        ExpectClean(result);
        EXPECT_TRUE(std::any_of(result.notes.begin(), result.notes.end(), [](const auto& note) { return note.find("stick out") != std::string::npos; }));
        EXPECT_GT(result.review.mostLeft, 0.5) << "and says what stays";
    }
}

TEST(MachiningJob, StartingValuesMillAnOrdinaryPart) {
    const auto hole = KernelAdapter::MakeCylinder(17, 12, {{40, 30, 13}}).value;
    const auto body = KernelAdapter::Boolean(KernelAdapter::MakeBox(80, 60, 25).value, hole, kernel::BooleanOp::Cut).value;
    MachiningPlan plan;
    plan.mill = {StarterSetup("body")};
    const auto result = RunMill(plan, 0, [&](const std::string&) { return kernel::MeshFromShape(body, 0.01).value; });
    ExpectClean(result);
    EXPECT_LT(result.review.mostLeft, 1.5) << "only what a ball end mill leaves where the wall meets the ground";
    for (const auto& note : result.notes) {
        EXPECT_EQ(note.find("narrow"), std::string::npos) << note;
    }
}

TEST(MachiningJob, CutsBodiesOutOfSheets) {
    FlatSetup setup;
    setup.name = "Plates";
    setup.sheet.thickness = 4.0;
    setup.sheet.width = 200.0;
    setup.sheet.depth = 100.0;
    const auto plate = kernel::FindFlatOutline(KernelAdapter::MakeBox(60, 40, 4).value);
    ASSERT_TRUE(plate) << plate.error;
    const auto result = RunFlat(setup, {{"Plate", plate.value, 7, true}});
    EXPECT_FALSE(result.IsBlocked()) << result.problem;
    ASSERT_GE(result.sheets.size(), 2U);
    EXPECT_EQ(result.sheets[1].file.name, "Plates 2");
    EXPECT_EQ(result.nest.placements.size(), 7U);
    EXPECT_TRUE(result.notes.empty());
    const auto& dxf = result.sheets[0].dxf;
    std::size_t lines = 0;
    for (auto at = dxf.find("\nLINE\n"); at != std::string::npos; at = dxf.find("\nLINE\n", at + 1)) {
        ++lines;
    }
    EXPECT_EQ(lines, 4 * (result.sheets[0].parts.size() + 1));

    setup.sheet.thickness = 3.0;
    setup.sheet.most = 1;
    const auto less = RunFlat(setup, {{"Plate", plate.value, 7, true}});
    EXPECT_EQ(less.notes.size(), 2U); // Another thickness, and no place for all
    setup.sheet.width = 50.0;
    EXPECT_NE(RunFlat(setup, {{"Plate", plate.value, 1, true}}).problem, "");
}

TEST(MachiningJob, KeepsItsPlanAsText) {
    MachiningPlan plan = PlanFor(PartSide::Left);
    plan.mill[0].name = "First \"side\"";
    plan.mill[0].machine = UsualMachine(MachineKind::Mill, Controller::Mach3);
    plan.mill[0].machine.travel = {600.0, 400.0, 100.0};
    plan.mill[0].machine.pauseInMilliseconds = true;
    plan.mill[0].zeroY = ZeroAt::High;
    plan.mill[0].goesOn = true;
    FlatSetup flat;
    flat.items = {{"body", 3, false}};
    flat.machine.kind = MachineKind::Plasma;
    flat.process.kerf = 1.4;
    flat.process.tool.diameter = 3.175;
    plan.flat = {flat};
    const auto text = ToJson(plan);
    const auto read = PlanFromJson(text);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(ToJson(read.value), text);
    EXPECT_EQ(read.value.mill[0].name, "First \"side\"");
    EXPECT_EQ(read.value.mill[0].side, PartSide::Left);
    EXPECT_EQ(read.value.mill[0].tools[1].shape, ToolShape::Ball);
    EXPECT_EQ(read.value.mill[0].operations.size(), 3U);
    EXPECT_DOUBLE_EQ(read.value.flat[0].process.tool.diameter, 3.175);
    EXPECT_EQ(ToJson(MachiningPlan{}), "");
    EXPECT_TRUE(PlanFromJson("").value.IsEmpty());
    const auto tools = ToolsFromJson(ToJson(plan.mill[0].tools));
    ASSERT_TRUE(tools);
    EXPECT_EQ(tools.value.size(), 2U);
}

TEST(MachiningJob, DamagedTextNeverCrashes) {
    EXPECT_FALSE(PlanFromJson("{"));
    EXPECT_FALSE(PlanFromJson("[1]"));
    EXPECT_FALSE(PlanFromJson(std::string(100000, '[')));
    EXPECT_FALSE(PlanFromJson(R"({"mill":[{"zeroPoint":1e300}]})"));
    const auto odd = PlanFromJson(R"({"mill":[5,{"side":99,"margin":"x","tools":7,"operations":[{"kind":-3,"feed":1e999}]}],"flat":{}})");
    if (odd) { // 1e999 is not a number for some versions of the reader
        EXPECT_EQ(odd.value.mill.at(0).side, PartSide::Top);
    }
    MachiningPlan plan = PlanFor(PartSide::Top);
    FlatSetup flat;
    flat.items = {{"body", 3, false}};
    plan.flat = {flat};
    const auto text = ToJson(plan);
    for (std::size_t i = 0; i < text.size(); i += 3) {
        for (const char c : {'9', '-', '"', '{', ']', 'e'}) {
            auto damaged = text;
            damaged[i] = c;
            (void)PlanFromJson(damaged);
        }
        (void)PlanFromJson(text.substr(0, i));
    }
}

} // namespace
