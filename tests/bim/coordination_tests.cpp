#include "sample_house.hpp"
#include "spark3d/bim/coordination.hpp"
#include "spark3d/bim/design_options.hpp"
#include "spark3d/bim/building_view.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/model_diff.hpp"
#include "spark3d/bim/phases.hpp"

#include <chrono>
#include <cmath>
#include <iostream>

using namespace spark3d::bim;

namespace {

IfcElement RunPart(const char* id, IfcElementType type, IfcDiscipline trade, Vec3 from, Vec3 to, double size) {
    IfcElement part;
    part.globalId = part.name = id;
    part.type = type;
    part.discipline = trade;
    part.levelGlobalId = "LVL_1";
    SetForm(part, RunForm(from, to, size, size));
    return part;
}

/// A beam along x, and a pipe that crosses 100 mm below it
IfcDocument BeamAndPipe(double pipeAt = 1.7) {
    auto building = EmptyBuilding("Two", 1, 3.0);
    building.AddElement(RunPart("BEAM", IfcElementType::Beam, IfcDiscipline::Structure, {0, 0, 2}, {4, 0, 2}, 0.2));
    building.AddElement(RunPart("PIPE", IfcElementType::Pipe, IfcDiscipline::MEP, {2, -2, pipeAt}, {2, 2, pipeAt}, 0.2));
    UpdateShapes(building);
    return building;
}

Coordination Usual() {
    return ReadCoordination("");
}

} // namespace

TEST(Coordination, ARuleAsksForRoomBetweenParts) {
    const auto building = BeamAndPipe();
    auto all = Usual();
    EXPECT_TRUE(FindCollisions(building, all).empty());
    all.rules.push_back({"Room around pipes", {std::nullopt, IfcElementType::Pipe}, {}, 0.15});
    const auto found = FindCollisions(building, all);
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].rule, "Room around pipes");
    EXPECT_NEAR(found[0].depth, -0.1, 3e-3); // The pipe has twelve sides.
    EXPECT_NEAR(found[0].issue.midpoint.z, 1.85, 1e-2);
    all.rules.back().clearance = 0.09;
    EXPECT_TRUE(FindCollisions(building, all).empty());
    all.rules.back().clearance = 0.15;
    all.rules.back().isOn = false;
    EXPECT_TRUE(FindCollisions(building, all).empty());
}

TEST(Coordination, APipeIsLedBelowWithTheClearanceOfItsRule) {
    auto building = BeamAndPipe(2.0);
    const auto beam = *building.FindElement("BEAM");
    const auto pipe = *building.FindElement("PIPE");
    ASSERT_TRUE(LeadBelow(building, beam, pipe, 0.15));
    EXPECT_NEAR(building.FindElement("PIPE")->bounds.max.z, 1.9 - 0.15, 1e-6);
    auto low = BeamAndPipe(2.0);
    EXPECT_FALSE(LeadBelow(low, beam, pipe, 1.8)); // Under the floor
    auto onlyBeam = EmptyBuilding("One", 1, 3.0);
    onlyBeam.AddElement(beam);
    EXPECT_FALSE(LeadBelow(onlyBeam, beam, pipe, 0.0)); // The pipe is in another file.
}

TEST(Coordination, ALevelWithManyWallsOfOneMaterialIsQuick) {
    // 50 rows of 50 squares, each with two walls that end at others
    auto building = EmptyBuilding("Many", 1, 3.0);
    for (int i = 0; i < 5000; ++i) {
        const double x = 4.0 * (i / 2 % 50);
        const double y = 4.0 * (i / 100);
        const Vec3 to = i % 2 == 0 ? Vec3{x + 4.0, y, 0} : Vec3{x, y + 4.0, 0};
        building.AddElement(RunPart(("WALL_" + std::to_string(i)).c_str(), IfcElementType::Wall, IfcDiscipline::Architecture, {x, y, 0}, to, 0.2));
    }
    const auto start = std::chrono::steady_clock::now();
    UpdateShapes(building);
    const auto shapes = std::chrono::steady_clock::now();
    ViewOfBuilding plan;
    plan.level = building.Levels().front().globalId;
    const auto picture = PictureOf(building, plan);
    const auto drawn = std::chrono::steady_clock::now();
    EXPECT_TRUE(FindCollisions(building, Usual()).empty());
    const auto end = std::chrono::steady_clock::now();
    const auto seconds = [](auto from, auto to) { return std::chrono::duration<double>(to - from).count(); };
    std::cout << "5000 walls: shapes " << seconds(start, shapes) << " s, plan " << seconds(shapes, drawn) << " s, collisions " << seconds(drawn, end) << " s\n";
    EXPECT_GT(picture.lines.size(), 5000U);
    EXPECT_LT(seconds(start, end), 60.0); // Only a way that takes the square of the number would need this long.
}

TEST(Coordination, SlantedPartsAreMeasuredAndNotTheirBounds) {
    auto building = EmptyBuilding("Two", 1, 3.0);
    building.AddElement(RunPart("BEAM", IfcElementType::Beam, IfcDiscipline::Structure, {0, 0, 2}, {4, 4, 2}, 0.2));
    building.AddElement(RunPart("PIPE", IfcElementType::Pipe, IfcDiscipline::MEP, {1, 0, 2}, {5, 4, 2}, 0.2));
    UpdateShapes(building);
    auto all = Usual();
    all.rules = {{"Room", {}, {}, 1.0}};
    const auto found = FindCollisions(building, all);
    ASSERT_EQ(found.size(), 1U);
    EXPECT_NEAR(found[0].depth, -(std::sqrt(0.5) - 0.2), 3e-3);
}

TEST(Coordination, WhatWasAcceptedStaysSoUntilItGetsWorse) {
    auto all = Usual();
    const auto first = FindCollisions(BeamAndPipe(1.85), all);
    ASSERT_EQ(first.size(), 1U);
    EXPECT_FALSE(first[0].isAccepted);
    Accept(all, first[0], "Has a sleeve");
    all = ReadCoordination(WriteCoordination(all));
    const auto again = FindCollisions(BeamAndPipe(1.85), all);
    ASSERT_EQ(again.size(), 1U);
    EXPECT_TRUE(again[0].isAccepted);
    EXPECT_EQ(again[0].note, "Has a sleeve");
    EXPECT_FALSE(FindCollisions(BeamAndPipe(1.95), all)[0].isAccepted);
    Reopen(all, again[0]);
    EXPECT_FALSE(FindCollisions(BeamAndPipe(1.85), all)[0].isAccepted);
}

TEST(Coordination, TornDownPartsDoNotMeetNewOnes) {
    auto building = BeamAndPipe(2.0);
    ASSERT_EQ(FindCollisions(building, Usual()).size(), 1U);
    building.EditElements()[0].phase = BimPhase::Demolished;
    EXPECT_TRUE(FindCollisions(building, Usual()).empty());
    EXPECT_TRUE(building.DetectClashes(true, 0.0).empty());
}

TEST(Coordination, TheRecordKeepsAllAndForgivesDamage) {
    auto all = Usual();
    EXPECT_EQ(WriteCoordination(all), "");
    all.rules.push_back({"Ducts", {IfcDiscipline::MEP, IfcElementType::Duct}, {IfcDiscipline::Structure, {}}, 0.05, true, false});
    all.accepted.push_back({"A", "B", 0.02, "Fine", "2026-01-31"});
    all.links.push_back({"1", "structure.ifc", {1, 2, 3}, 30.0, false});
    EXPECT_EQ(ReadCoordination(WriteCoordination(all)), all);
    EXPECT_EQ(ReadCoordination("[1,{").rules, UsualRules());
    EXPECT_EQ(ReadCoordination(R"({"rules":[{"first":{"kind":99,"trade":-1},"clearance":1e99}],"links":[{},5]})").rules[0], (CollisionRule{"", {}, {}, 0.0}));
}

TEST(Coordination, ALinkedBuildingIsPlacedAndChecked) {
    IfcDocument pipes = BeamAndPipe(2.0);
    pipes.RemoveElement("BEAM");
    IfcDocument beam = BeamAndPipe(2.0);
    beam.RemoveElement("PIPE");
    auto both = beam;
    AddLinkedParts(both, pipes, {"1", "pipes.ifc", {}, 0.0});
    ASSERT_EQ(both.Elements().size(), 2U);
    EXPECT_TRUE(IsLinkedPart(both.Elements()[1].globalId));
    EXPECT_EQ(FindCollisions(both, Usual()).size(), 1U);
    both = beam;
    AddLinkedParts(both, pipes, {"1", "pipes.ifc", {0, 0, 1}, 90.0});
    const auto& box = both.Elements()[1].bounds; // From along y to along x
    const auto& before = pipes.Elements()[0].bounds;
    EXPECT_NEAR(box.min.x, -before.max.y, 1e-9);
    EXPECT_NEAR(box.max.x, -before.min.y, 1e-9);
    EXPECT_NEAR(box.Center().z, 3.0, 1e-9);
    EXPECT_NEAR(SolidVolume(both.Elements()[1]), SolidVolume(pipes.Elements()[0]), 1e-9);
    EXPECT_TRUE(FindCollisions(both, Usual()).empty());
}

TEST(DesignOptions, OnlyOneOfASetIsBuilt) {
    auto house = SampleHouse();
    const auto count = house.Elements().size();
    const auto without = AddDesignOption(house, "Kitchen", "Closed");
    const auto open = AddDesignOption(house, "Kitchen", "Open");
    ASSERT_TRUE(without);
    ASSERT_TRUE(open);
    EXPECT_FALSE(AddDesignOption(house, "Kitchen", "Open"));
    ASSERT_TRUE(PutIntoOption(house, {"WALL_IN"}, without.value)); // With its door
    ASSERT_TRUE(BimAuthoring::AddWallBetween(house, "WALL_SHORT", "Short", "LVL_1", {4, 0, 0}, {4, 2, 0}, 0.1, 2.8, "Gypsum"));
    ASSERT_TRUE(PutIntoOption(house, {"WALL_SHORT"}, open.value));
    UpdateShapes(house);
    EXPECT_TRUE(HasOtherOptions(house));

    const auto main = WithOptions(house);
    EXPECT_EQ(main.Elements().size(), count);
    EXPECT_FALSE(main.FindElement("WALL_SHORT"));
    const auto other = WithOptions(house, {{"Kitchen", open.value}});
    EXPECT_EQ(other.Elements().size(), count - 1);
    EXPECT_FALSE(other.FindElement("DOOR_2"));
    EXPECT_TRUE(other.FindElement("WALL_SHORT"));
    // The short wall ends at the face of the outer one, as if the long one were not there.
    EXPECT_NEAR(house.FindElement("WALL_SHORT")->bounds.min.y, 0.15, 1e-6);
    EXPECT_NEAR(house.FindElement("WALL_IN")->bounds.min.y, 0.15, 1e-6);

    const auto text = house.SerializeIfc4();
    ASSERT_TRUE(text);
    auto again = IfcDocument::ParseIfc4(text.value);
    ASSERT_TRUE(again);
    EXPECT_EQ(DesignOptionsOf(again.value), DesignOptionsOf(house));
    EXPECT_EQ(OptionOf(again.value, *again.value.FindElement("WALL_SHORT")), open.value);

    ASSERT_TRUE(MakeMainOption(again.value, open.value));
    EXPECT_FALSE(WithOptions(again.value).FindElement("WALL_IN"));
    ASSERT_TRUE(RemoveDesignOption(again.value, open.value));
    EXPECT_FALSE(again.value.FindElement("WALL_SHORT"));
    EXPECT_TRUE(DesignOptionsOf(again.value)[0].isMain);
    EXPECT_FALSE(HasOtherOptions(again.value));
}

TEST(DesignOptions, AnEmptyOptionIsKept) {
    auto house = SampleHouse();
    ASSERT_TRUE(AddDesignOption(house, "Roof", "Flat"));
    ASSERT_TRUE(AddDesignOption(house, "Roof", "Steep"));
    const auto again = IfcDocument::ParseIfc4(house.SerializeIfc4().value);
    ASSERT_TRUE(again);
    EXPECT_EQ(DesignOptionsOf(again.value).size(), 2U);
    EXPECT_EQ(DesignOptionsOf(again.value), DesignOptionsOf(house));
}

TEST(Phases, EachViewShowsItsPartsAndTheWallsCloseAgain) {
    auto house = SampleHouse();
    auto& parts = house.EditElements();
    for (auto& part : parts) {
        part.phase = part.globalId == "WINDOW_1" ? BimPhase::Demolished : part.globalId == "WINDOW_2" ? BimPhase::NewConstruction : BimPhase::Existing;
    }
    UpdateShapes(house);
    const auto before = InPhase(house, PhaseView::Before);
    const auto after = InPhase(house, PhaseView::After);
    EXPECT_TRUE(before.FindElement("WINDOW_1"));
    EXPECT_FALSE(before.FindElement("WINDOW_2"));
    EXPECT_FALSE(after.FindElement("WINDOW_1"));
    // The first wall holds a window of 2 by 1.2 m, the third one of 1 by 1.2 m.
    const auto volume = [](const IfcDocument& of, const char* id) { return SolidVolume(*of.FindElement(id)); };
    EXPECT_NEAR(volume(after, "WALL_11") - volume(before, "WALL_11"), 2.0 * 1.2 * 0.3, 1e-6);
    EXPECT_NEAR(volume(before, "WALL_13") - volume(after, "WALL_13"), 1.0 * 1.2 * 0.3, 1e-6);
    EXPECT_EQ(InPhase(house, PhaseView::Demolition).FindElement("WINDOW_1")->phase, BimPhase::Demolished);
    EXPECT_EQ(InPhase(house, PhaseView::Everything).Elements().size(), house.Elements().size());
    ViewOfBuilding plan;
    plan.level = "LVL_1";
    const auto shows = [&](const IfcDocument& of) {
        const auto picture = PictureOf(of, plan);
        return std::any_of(picture.lines.begin(), picture.lines.end(), [](const auto& line) { return line.part == "WINDOW_1"; });
    };
    EXPECT_FALSE(shows(house));
    plan.demolished = true;
    EXPECT_TRUE(shows(house));
}

TEST(Versions, AMovedWindowChangesTheShapeOfItsWall) {
    const auto old = SampleHouse();
    auto now = old;
    auto window = *now.FindElement("WINDOW_1");
    auto form = *window.form;
    for (auto& p : form.line) {
        p.x += 0.5;
    }
    SetForm(window, form);
    now.UpdateElement(window);
    UpdateShapes(now);
    const auto report = BimModelDiff::Compare(old, now);
    ASSERT_EQ(report.entries.size(), 2U);
    for (const auto& each : report.entries) {
        EXPECT_EQ(each.changes, std::vector<std::string>{each.globalId == "WINDOW_1" ? "place" : "shape"}) << each.globalId;
    }
    // A file that was saved and opened is the same building.
    const auto again = IfcDocument::ParseIfc4(old.SerializeIfc4().value);
    ASSERT_TRUE(again.ok) << again.error;
    EXPECT_TRUE(BimModelDiff::Compare(old, again.value).entries.empty()) << BimModelDiff::FormatReportText(BimModelDiff::Compare(old, again.value));
}
