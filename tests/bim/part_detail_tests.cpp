#include "sample_house.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/schedules.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <set>

using namespace spark3d::bim;

namespace {

IfcDocument Frame(const std::string& material) {
    auto building = EmptyBuilding("Frame", 2, 3.0);
    EXPECT_TRUE(BimAuthoring::AddStructuralColumn(building, "C1", "Column 1", "LVL_1", "LVL_2", 0, 0, 0.3, material));
    EXPECT_TRUE(BimAuthoring::AddStructuralColumn(building, "C2", "Column 2", "LVL_1", "LVL_2", 5, 0, 0.3, material));
    EXPECT_TRUE(BimAuthoring::AddStructuralBeam(building, "B", "Beam 1", "LVL_2", {0, 0, 0}, {5, 0, 0}, 0.25, 0.4, 0.0, material));
    UpdateShapes(building);
    return building;
}

std::vector<IfcElement> DetailsOf(const IfcDocument& building, const std::string& host) {
    std::vector<IfcElement> out;
    std::copy_if(building.Elements().begin(), building.Elements().end(), std::back_inserter(out), [&](const auto& each) { return IsDetail(each) && each.hostGlobalId == host; });
    return out;
}

bool IsIn(const Aabb3& a, const Aabb3& b, double margin) {
    return a.min.x > b.min.x + margin && a.min.y > b.min.y + margin && a.min.z > b.min.z + margin && a.max.x < b.max.x - margin && a.max.y < b.max.y - margin && a.max.z < b.max.z - margin;
}

} // namespace

TEST(PartDetails, ABeamGetsBarsAndStirrupsWithinItsCover) {
    auto building = Frame("Concrete C30/37");
    ASSERT_TRUE(Reinforce(building, {"B"}, Reinforcement{20.0, 4, 2, 8.0, 200.0, 35.0}));
    const auto bars = DetailsOf(building, "B");
    const auto straight = std::count_if(bars.begin(), bars.end(), [](const auto& each) { return each.form->line.size() == 2; });
    EXPECT_EQ(straight, 6);
    EXPECT_EQ(bars.size(), 6U + 26U); // 4.93 m in steps of up to 200 mm
    std::set<std::string> ids;
    for (const auto& bar : bars) {
        EXPECT_EQ(bar.type, IfcElementType::Rebar);
        EXPECT_TRUE(IsIn(bar.bounds, building.FindElement("B")->bounds, 0.0345)) << bar.name;
        ids.insert(bar.globalId);
    }
    EXPECT_EQ(ids.size(), bars.size());
    EXPECT_NEAR(PartAmounts(building).MassOf(bars.front()), 4.93 * 2.466, 0.05); // 20 mm bars weigh 2.47 kg for each meter.

    // They follow the beam and leave with it.
    ASSERT_TRUE(MoveParts(building, {"B"}, {0, 0, -0.5}));
    UpdateShapes(building);
    EXPECT_EQ(DetailsOf(building, "B").size(), bars.size());
    EXPECT_NEAR(DetailsOf(building, "B").front().bounds.min.z, bars.front().bounds.min.z - 0.5, 1e-9);
    ASSERT_TRUE(Reinforce(building, {"B"}, std::nullopt));
    EXPECT_TRUE(DetailsOf(building, "B").empty());
}

TEST(PartDetails, ColumnsFloorsAndFootings) {
    auto building = Frame("Concrete C30/37");
    ASSERT_TRUE(Reinforce(building, {"C1", "C2"}, Reinforcement{16.0, 3, 3, 8.0, 150.0, 30.0}));
    const auto bars = DetailsOf(building, "C1");
    EXPECT_EQ(std::count_if(bars.begin(), bars.end(), [](const auto& each) { return each.form->line.size() == 2; }), 8);
    ASSERT_TRUE(BimAuthoring::AddOutline(building, "FLOOR", "Floor", "LVL_2", IfcElementType::Slab, {{{0, 0, 0}, {5, 0, 0}, {5, 4, 0}, {0, 4, 0}}, {{2, 1, 0}, {3, 1, 0}, {3, 2, 0}, {2, 2, 0}}}, 0.2, "Concrete"));
    ASSERT_TRUE(Reinforce(building, {"FLOOR"}, Reinforcement{10.0, 0, 0, 0.0, 150.0, 25.0}));
    const auto mat = DetailsOf(building, "FLOOR");
    EXPECT_GT(mat.size(), 60U);
    for (const auto& bar : mat) {
        const auto& box = bar.bounds;
        EXPECT_FALSE(box.max.x > 2.0 && box.min.x < 3.0 && box.max.y > 1.0 && box.min.y < 2.0) << "A bar goes through the hole.";
        EXPECT_TRUE(IsIn(box, building.FindElement("FLOOR")->bounds, 0.024));
    }
    EXPECT_FALSE(Reinforce(building, {"FLOOR"}, Reinforcement{10.0, 0, 0, 0.0, 150.0, 99.0}));
    EXPECT_FALSE(Reinforce(building, {"FLOOR"}, Reinforcement{10.0, 0, 0, 0.0, 1.0, 25.0}));
    EXPECT_EQ(DetailsOf(building, "FLOOR").size(), mat.size());
}

TEST(PartDetails, TurnedAndCopiedPartsBringTheirBars) {
    auto building = Frame("Concrete C30/37");
    ASSERT_TRUE(Reinforce(building, {"B"}, Reinforcement{}));
    const auto count = DetailsOf(building, "B").size();
    ASSERT_TRUE(TurnParts(building, {"B"}, {0, 0, 0}, 30.0));
    UpdateShapes(building);
    for (const auto& bar : DetailsOf(building, "B")) {
        EXPECT_TRUE(IsIn(bar.bounds, building.FindElement("B")->bounds, 0.02));
    }
    const auto copy = CopyPart(building, "B", {0, 3, 0});
    ASSERT_TRUE(copy);
    UpdateShapes(building);
    EXPECT_EQ(DetailsOf(building, copy.value).size(), count);
    building.RemoveElement(copy.value, true);
    UpdateShapes(building);
    EXPECT_TRUE(DetailsOf(building, copy.value).empty());
}

TEST(PartDetails, ABeamIsCutToThePlateOfItsJoint) {
    auto building = Frame("Steel S235");
    ASSERT_TRUE(SetJoint(building, "B", JointPlace::Start, SteelJoint{20.0, 20, 3, 2}));
    ASSERT_TRUE(SetJoint(building, "B", JointPlace::End, SteelJoint{20.0, 20, 3, 2}));
    const auto beam = *building.FindElement("B");
    EXPECT_NEAR(beam.bounds.min.x, 0.15 + 0.02, 1e-9);
    EXPECT_NEAR(beam.bounds.max.x, 5.0 - 0.15 - 0.02, 1e-9);
    const auto parts = DetailsOf(building, "B");
    ASSERT_EQ(parts.size(), 4U);
    EXPECT_EQ(parts[0].ifcClass, "IFCPLATE");
    EXPECT_NEAR(parts[0].bounds.min.x, 0.15, 1e-9);
    EXPECT_NEAR(parts[0].bounds.SizeX(), 0.02, 1e-9);
    EXPECT_NEAR(SolidVolume(parts[0]), 0.02 * 0.25 * 0.42, 1e-9);
    EXPECT_EQ(parts[1].name, "6 bolts M20");
    EXPECT_NEAR(StrengthOf(SteelJoint{20.0, 20, 3, 2}).shearKn, 6 * 94.1, 0.5); // The tables for M20 8.8 say 94.1 kN.
    EXPECT_NEAR(StrengthOf(SteelJoint{20.0, 20, 3, 2}).pullKn, 6 * 141.1, 0.5);

    // Again, and the beam does not move.
    ASSERT_TRUE(SetJoint(building, "B", JointPlace::Start, SteelJoint{20.0, 16, 2, 2}));
    EXPECT_NEAR(building.FindElement("B")->bounds.min.x, 0.17, 1e-9);
    EXPECT_EQ(JointOf(*building.FindElement("B"), JointPlace::Start)->bolt, 16);
    EXPECT_FALSE(SetJoint(building, "B", JointPlace::Start, SteelJoint{20.0, 30, 12, 2}));
    EXPECT_FALSE(SetJoint(building, "B", JointPlace::Foot, SteelJoint{}));
}

TEST(PartDetails, AColumnStandsOnItsPlate) {
    auto building = Frame("Steel S235");
    ASSERT_TRUE(SetJoint(building, "C1", JointPlace::Foot, SteelJoint{25.0, 24, 2, 2}));
    EXPECT_NEAR(building.FindElement("C1")->bounds.min.z, 0.025, 1e-9);
    EXPECT_NEAR(building.FindElement("C1")->bounds.max.z, 3.0, 1e-9);
    const auto parts = DetailsOf(building, "C1");
    ASSERT_EQ(parts.size(), 2U);
    EXPECT_NEAR(parts[0].bounds.min.z, 0.0, 1e-9);
    EXPECT_NEAR(parts[0].bounds.SizeX(), 0.3 + 8 * 0.024, 1e-9);
    ASSERT_TRUE(SetJoint(building, "C1", JointPlace::Foot, std::nullopt));
    EXPECT_NEAR(building.FindElement("C1")->bounds.min.z, 0.0, 1e-9);
    EXPECT_TRUE(DetailsOf(building, "C1").empty());
}

TEST(PartDetails, StayInTheFile) {
    auto building = Frame("Concrete C30/37");
    ASSERT_TRUE(Reinforce(building, {"B"}, Reinforcement{}));
    ASSERT_TRUE(SetJoint(building, "C1", JointPlace::Foot, SteelJoint{}));
    auto read = IfcDocument::ParseIfc4(building.SerializeIfc4().value);
    ASSERT_TRUE(read);
    std::vector<std::string> before;
    std::vector<std::string> after;
    for (const auto& each : read.value.Elements()) {
        before.push_back(each.globalId);
    }
    EXPECT_EQ(before.size(), building.Elements().size());
    UpdateShapes(read.value); // Nothing has changed, so all of them stay.
    for (const auto& each : read.value.Elements()) {
        after.push_back(each.globalId);
    }
    EXPECT_EQ(before, after);
    EXPECT_EQ(ReinforcementOf(*read.value.FindElement("B")), Reinforcement{});
}

TEST(PartDetails, ListsOfSteelAndBars) {
    auto building = Frame("Steel S235");
    ASSERT_TRUE(SetJoint(building, "B", JointPlace::Start, SteelJoint{}));
    ASSERT_TRUE(SetJoint(building, "B", JointPlace::End, SteelJoint{}));
    const auto steel = ScheduleOf(building, ScheduleKind::Steel);
    ASSERT_EQ(steel.lines.size(), 4U); // The beam, bolts, columns and plates
    const auto columns = std::find_if(steel.lines.begin(), steel.lines.end(), [](const auto& line) { return line.cells[0].text == "Column"; });
    ASSERT_NE(columns, steel.lines.end());
    EXPECT_EQ(columns->ids.size(), 2U);
    EXPECT_EQ(columns->cells[1].text, "300 x 300 mm");
    EXPECT_NEAR(*columns->cells[3].number, 3.0, 1e-9);
    EXPECT_NEAR(*columns->cells[5].number, PartAmounts(building).MassOf(*building.FindElement("C1")) * 2.0, 1e-6);
    auto concrete = Frame("Concrete C30/37");
    ASSERT_TRUE(Reinforce(concrete, {"B", "C1"}, Reinforcement{}));
    EXPECT_TRUE(ScheduleOf(concrete, ScheduleKind::Steel).lines.empty());
    const auto bars = ScheduleOf(concrete, ScheduleKind::Bars);
    EXPECT_EQ(bars.lines.size(), 4U); // Bars and stirrups of two parts
    const auto pieces = PiecesToCut(concrete);
    EXPECT_EQ(pieces.size(), 4U);
    EXPECT_EQ(ScheduleOf(concrete, ScheduleKind::Parts).lines.size(), 4U);
}
