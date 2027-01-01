// How the command search finds commands by names, other words and in spite of slips.
#include "spark3d/ui/shell/command_matching.hpp"

#include <gtest/gtest.h>

using namespace spark3d::ui::shell;

namespace {

const std::vector<SearchableCommand> kCommands{
    {"Extrude", "3D Model", "E", "Turns a sketch into a body.", true},
    {"Fillet", "3D Model", "F", "Rounds edges.", true},
    {"Chamfer", "3D Model", "CH", "Cuts edges off at an angle.", true},
    {"Shell", "3D Model", "SH", "Leaves only the walls of a body.", true},
    {"Fillet", "Sketch", "F", "Rounds a corner of the sketch.", false},
    {"Rectangular Pattern", "3D Model", "RP", "Repeats a body in rows and columns.", true},
    {"Hole Wizard", "3D Model", "H", "Makes holes for screws.", true},
    {"Grill", "3D Model", "", "Makes openings with ribs.", true},
    {"Rule Fillet", "3D Model", "", "Rounds edges by a rule.", true},
    {"Free Move", "Assemble", "V", "Moves a part by dragging it.", true},
    {"Interference", "Assemble", "IA", "Finds parts that overlap.", true},
};

std::string First(std::string_view typed) {
    const auto found = FindCommands(typed, kCommands);
    return found.empty() ? std::string() : kCommands[found.front()].label;
}

} // namespace

TEST(CommandMatchingTest, FindsNamesPartsKeysAndInitials) {
    EXPECT_EQ(First("Shell"), "Shell");
    EXPECT_EQ(First("extr"), "Extrude");
    EXPECT_EQ(First("ch"), "Chamfer");
    EXPECT_EQ(First("rect pat"), "Rectangular Pattern");
    EXPECT_EQ(First("pattern rectangular"), "Rectangular Pattern");
    EXPECT_EQ(First("freemove"), "Free Move");
}

TEST(CommandMatchingTest, ForgivesSlips) {
    EXPECT_EQ(First("filet"), "Fillet");
    EXPECT_EQ(First("chmafer"), "Chamfer");
    EXPECT_EQ(First("extrdue"), "Extrude");
    EXPECT_EQ(First("rectanguler"), "Rectangular Pattern");
}

TEST(CommandMatchingTest, KnowsOtherWords) {
    EXPECT_EQ(First("round"), "Fillet");
    EXPECT_EQ(First("bevel"), "Chamfer");
    EXPECT_EQ(First("hollow"), "Shell");
    EXPECT_EQ(First("drill"), "Hole Wizard"); // Not Grill
    EXPECT_EQ(First("clearance"), "Interference");
    EXPECT_FALSE(CommandsWithOtherWords().empty());
}

TEST(CommandMatchingTest, UsableCommandsComeFirst) {
    const auto found = FindCommands("fillet", kCommands);
    ASSERT_GE(found.size(), 2U);
    EXPECT_EQ(found[0], 1U);
    EXPECT_EQ(found[1], 4U);
}

TEST(CommandMatchingTest, NothingFitsNonsenseAndTheLimitHolds) {
    EXPECT_TRUE(FindCommands("xyzzyqq", kCommands).empty());
    EXPECT_TRUE(FindCommands("", kCommands).empty());
    EXPECT_TRUE(FindCommands("   ", kCommands).empty());
    EXPECT_TRUE(FindCommands("shell xyzzyqq", kCommands).empty());
    EXPECT_LE(FindCommands("e", kCommands, 2).size(), 2U);
}
