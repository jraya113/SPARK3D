#include "sample_house.hpp"
#include "spark3d/bim/part_marks.hpp"
#include "spark3d/bim/schedules.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

namespace {

using namespace spark3d::bim;
using Field = ScheduleColumn::Field;

const ScheduleLine* LineOf(const Schedule& list, const std::string& id) {
    const auto found = std::find_if(list.lines.begin(), list.lines.end(), [&](const ScheduleLine& line) { return std::find(line.ids.begin(), line.ids.end(), id) != line.ids.end(); });
    return found == list.lines.end() ? nullptr : &*found;
}

const ScheduleCell& Cell(const Schedule& list, const ScheduleLine& line, const std::string& column) {
    const auto found = std::find_if(list.columns.begin(), list.columns.end(), [&](const ScheduleColumn& each) { return each.name == column; });
    return line.cells.at(static_cast<std::size_t>(found - list.columns.begin()));
}

TEST(SchedulesTest, EveryLineHasAllColumns) {
    const auto house = SampleHouse();
    for (const auto kind : {ScheduleKind::Parts, ScheduleKind::Openings, ScheduleKind::Rooms, ScheduleKind::Materials, ScheduleKind::Types}) {
        const auto list = ScheduleOf(house, kind);
        EXPECT_FALSE(list.lines.empty());
        for (const auto& line : list.lines) {
            EXPECT_EQ(line.cells.size(), list.columns.size());
        }
        EXPECT_TRUE(ScheduleOf(IfcDocument{}, kind).lines.empty());
    }
}

TEST(SchedulesTest, ASizeChangesTheDoorInItsWall) {
    auto house = SampleHouse();
    ASSERT_TRUE(ChangeSchedule(house, ScheduleKind::Openings, {"DOOR_1"}, Field::Width, "1,2"));
    ASSERT_TRUE(ChangeSchedule(house, ScheduleKind::Openings, {"WINDOW_1"}, Field::Sill, "0.5"));
    const auto list = ScheduleOf(house, ScheduleKind::Openings);
    EXPECT_NEAR(Cell(list, *LineOf(list, "DOOR_1"), "Width").number.value_or(0.0), 1.2, 1e-9);
    EXPECT_NEAR(Cell(list, *LineOf(list, "DOOR_1"), "Height").number.value_or(0.0), 2.1, 1e-9);
    EXPECT_NEAR(Cell(list, *LineOf(list, "WINDOW_1"), "Above floor").number.value_or(0.0), 0.5, 1e-9);
    const auto door = *house.FindElement("DOOR_1");
    EXPECT_NEAR(door.bounds.SizeX(), 1.2, 1e-9);
    EXPECT_NEAR(door.bounds.Center().x, 1.45, 1e-6) << "Its middle stays";
}

TEST(SchedulesTest, WhatDoesNotFitChangesNothing) {
    auto house = SampleHouse();
    const auto before = house.Elements();
    EXPECT_FALSE(ChangeSchedule(house, ScheduleKind::Openings, {"DOOR_1"}, Field::Height, "9"));
    EXPECT_FALSE(ChangeSchedule(house, ScheduleKind::Openings, {"DOOR_1"}, Field::Width, "wide"));
    EXPECT_FALSE(ChangeSchedule(house, ScheduleKind::Openings, {"DOOR_1"}, Field::Width, ""));
    EXPECT_FALSE(ChangeSchedule(house, ScheduleKind::Openings, {"DOOR_1"}, Field::Name, ""));
    EXPECT_FALSE(ChangeSchedule(house, ScheduleKind::Rooms, {"ROOM_1"}, Field::None, "20"));
    EXPECT_FALSE(ChangeSchedule(house, ScheduleKind::Rooms, {"GONE"}, Field::Name, "Bath"));
    EXPECT_EQ(house.Elements(), before);
}

TEST(SchedulesTest, MarksStayDifferent) {
    auto house = SampleHouse();
    ASSERT_TRUE(ChangeSchedule(house, ScheduleKind::Openings, {"DOOR_1"}, Field::Mark, "ENTRY"));
    EXPECT_EQ(MarksOf(house).at("DOOR_1"), "ENTRY");
    EXPECT_FALSE(ChangeSchedule(house, ScheduleKind::Openings, {"DOOR_2"}, Field::Mark, "ENTRY"));
    ASSERT_TRUE(ChangeSchedule(house, ScheduleKind::Openings, {"DOOR_1"}, Field::Mark, ""));
    EXPECT_NE(MarksOf(house).at("DOOR_1"), "ENTRY");
}

TEST(SchedulesTest, ATypeGetsItsCostAndAMaterialItsParts) {
    auto house = SampleHouse();
    ASSERT_TRUE(ChangeSchedule(house, ScheduleKind::Types, {"TYPE_CAVITY"}, Field::Cost, "400"));
    auto list = ScheduleOf(house, ScheduleKind::Types);
    const auto* type = LineOf(list, "TYPE_CAVITY");
    ASSERT_NE(type, nullptr);
    EXPECT_NEAR(Cell(list, *type, "Cost").number.value_or(0.0), 400.0 * Cell(list, *type, "Volume").number.value_or(0.0), 1e-6);
    EXPECT_FALSE(ChangeSchedule(house, ScheduleKind::Types, {"TYPE_CAVITY"}, Field::Cost, "-4"));

    list = ScheduleOf(house, ScheduleKind::Parts);
    const auto slabs = LineOf(list, "SLAB_1")->ids;
    ASSERT_TRUE(ChangeSchedule(house, ScheduleKind::Parts, slabs, Field::Material, "Wood"));
    EXPECT_EQ(house.FindElement("SLAB_1")->materialName, "Wood");
}

} // namespace
