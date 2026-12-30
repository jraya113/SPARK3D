#include "spark3d/machining/program_reader.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <numbers>
#include <string>

namespace {

using namespace spark3d::machining;

Machine Router(Controller controller = Controller::Grbl) {
    Machine machine = UsualMachine(MachineKind::Mill, controller);
    machine.fastestSpindle = 24000.0;
    machine.fastest = 3000.0;
    return machine;
}

bool Has(const Program& program, IssueKind kind, int line = -1) {
    return std::any_of(program.issues.begin(), program.issues.end(), [&](const Issue& issue) {
        return issue.kind == kind && (line < 0 || issue.line == line);
    });
}

const std::string kStart = "G21 G90\nG0 Z5\nG0 X0 Y0\nM3 S10000\n"; // 4 lines

TEST(MachiningReader, FollowsLinesArcsAndUnits) {
    const auto program = Read("%\n(a remark) G21 G90 G17\nG0 Z5\nG0 X0 Y0 ; there\nM3 S10000\nG4 P2\nG1 Z-1 F300\n"
                              "X10 F1000\nG3 X10 Y20 I0 J10\nN90 g1 x0\nG91 G0 Z6\nG90 G20 G0 X1\nM5\nM30\n%\n",
                              Router());
    EXPECT_TRUE(program.issues.empty()) << program.issues.front().message;
    ASSERT_EQ(program.motions.size(), 6U);
    EXPECT_FALSE(program.motions[0].rapid);
    EXPECT_EQ(program.motions[0].line, 7);
    EXPECT_DOUBLE_EQ(program.motions[0].feed, 300.0);
    EXPECT_NEAR(program.motions[2].turn, std::numbers::pi, 1e-9);
    EXPECT_NEAR(program.motions[2].At(0.5).x, 20.0, 1e-9);
    EXPECT_NEAR(program.motions[2].Length(), 10.0 * std::numbers::pi, 1e-9);
    EXPECT_DOUBLE_EQ(program.motions[4].to.z, 5.0);
    EXPECT_TRUE(program.motions[4].rapid);
    EXPECT_DOUBLE_EQ(program.motions[5].to.x, 25.4);
    EXPECT_NEAR(program.reach.max.x, 25.4, 1e-9);
    EXPECT_DOUBLE_EQ(program.pauses, 2.0);
    EXPECT_EQ(program.starts, 1);
}

TEST(MachiningReader, ReadsArcsByRadiusAndWholeTurns) {
    const auto program = Read(kStart + "G1 Z0 F100\nG2 X10 Y0 R5\nG2 X0 Y0 R5\nG3 X5 Y5 R-5\nG2 I5\nG3 X5 Y5 Z-1 I0 J-5\nM30\n",
                              Router());
    EXPECT_FALSE(program.IsBlocked());
    ASSERT_EQ(program.motions.size(), 6U);
    EXPECT_NEAR(program.motions[1].At(0.5).y, 5.0, 1e-9); // Clockwise from left to right goes over the top
    EXPECT_NEAR(program.motions[2].At(0.5).y, -5.0, 1e-9);
    EXPECT_NEAR(program.motions[3].turn, 1.5 * std::numbers::pi, 1e-9);
    EXPECT_NEAR(program.motions[4].turn, -2.0 * std::numbers::pi, 1e-9);
    EXPECT_NEAR(program.motions[5].turn, 2.0 * std::numbers::pi, 1e-9);
    EXPECT_DOUBLE_EQ(program.motions[5].to.z, -1.0);
}

TEST(MachiningReader, RefusesWhatCannotBeFollowed) {
    EXPECT_TRUE(Has(Read(kStart + "G1 X#5 F100\nM30\n", Router()), IssueKind::Unreadable, 5));
    EXPECT_TRUE(Has(Read(kStart + "G1 X F100\nM30\n", Router()), IssueKind::Unreadable, 5));
    EXPECT_TRUE(Has(Read(kStart + "G1 X1 X2 F100\nM30\n", Router()), IssueKind::Unreadable, 5));
    EXPECT_TRUE(Has(Read(kStart + "G0 G1 X1 F100\nM30\n", Router()), IssueKind::Unreadable, 5));
    EXPECT_TRUE(Has(Read(kStart + "(no end\nM30\n", Router()), IssueKind::Unreadable, 5));
    EXPECT_TRUE(Has(Read(kStart + "G81 X1 Z-3 R1 F100\nM30\n", Router()), IssueKind::UnknownCommand, 5));
    EXPECT_TRUE(Has(Read(kStart + "G41 X1\nM30\n", Router()), IssueKind::UnknownCommand, 5));
    EXPECT_TRUE(Has(Read(kStart + "G1 A90 F100\nM30\n", Router()), IssueKind::UnknownCommand, 5));
    EXPECT_TRUE(Has(Read(kStart + "G1 X5\nM30\n", Router()), IssueKind::NoFeed, 5));
    EXPECT_TRUE(Has(Read(kStart + "G1 X5 F9000\nM30\n", Router()), IssueKind::TooFast, 5));
    EXPECT_TRUE(Has(Read(kStart + "S90000\nG1 X5 F900\nM30\n", Router()), IssueKind::SpindleSpeed, 6));
    EXPECT_TRUE(Has(Read(kStart + "G2 X5 Y0 I1 J0 F900\nM30\n", Router()), IssueKind::BadArc, 5));
    EXPECT_TRUE(Has(Read(kStart + "G2 X5 Y0 R1 F900\nM30\n", Router()), IssueKind::BadArc, 5));
    EXPECT_TRUE(Has(Read("G21 G90\nM3 S1000\nG1 X5 F100\nM30\n", Router()), IssueKind::Unreadable, 3));
    EXPECT_TRUE(Has(Read(kStart, Router()), IssueKind::LeftRunning));
    EXPECT_FALSE(Read("", Router()).IsBlocked());
}

TEST(MachiningReader, KnowsWhatEachControllerKnows) {
    const std::string change = "G21 G90\nT2 M6\nG43 H2\nG0 Z5\nG0 X0 Y0\nM3 S900\nG1 X5 F100\nM5\nM30\n";
    EXPECT_TRUE(Has(Read(change, Router()), IssueKind::UnknownCommand, 2));
    EXPECT_TRUE(Has(Read(change, Router()), IssueKind::UnknownCommand, 3));
    const auto program = Read(change, Router(Controller::LinuxCnc));
    EXPECT_FALSE(program.IsBlocked());
    ASSERT_EQ(program.motions.size(), 1U);
    EXPECT_EQ(program.motions[0].tool, 2);

    auto mach = Router(Controller::Mach3);
    mach.pauseInMilliseconds = true;
    EXPECT_DOUBLE_EQ(Read("G4 P500\nM30\n", mach).pauses, 0.5);
}

TEST(MachiningReader, SeesTheTravelThatArcsNeed) {
    auto machine = Router();
    machine.travel = {25.0, 25.0, 25.0};
    EXPECT_FALSE(Has(Read(kStart + "G1 X20 F100\nM30\n", machine), IssueKind::Travel));
    EXPECT_TRUE(Has(Read(kStart + "G3 I20 F100\nM30\n", machine), IssueKind::Travel));
}

TEST(MachiningReader, DoesNotTrustAPlaceThatOnlyTheMachineKnows) {
    const auto program = Read(kStart + "G53 G0 Z0\nG1 X5 F100\nM30\n", Router());
    EXPECT_TRUE(Has(program, IssueKind::UnknownCommand, 5));
    EXPECT_TRUE(Has(program, IssueKind::Unreadable, 6));
    const auto fine = Read(kStart + "G53 G0 Z0\nG0 X5\nG0 Z5\nM30\n", Router());
    EXPECT_FALSE(fine.IsBlocked());
    EXPECT_FALSE(fine.issues.empty());
}

TEST(MachiningReader, RemarksDoNotHideAFault) {
    std::string text = kStart;
    for (int i = 0; i < 300; ++i) {
        text += "G53 G0 Z0\n";
    }
    EXPECT_TRUE(Read(text + "G99\nM30\n", Router()).IsBlocked());
}

TEST(MachiningReader, LaserBurnsOnlyWithPower) {
    const auto laser = UsualMachine(MachineKind::Laser, Controller::Grbl);
    const auto program = Read("G21 G90\nG0 Z0\nG0 X0 Y0\nM4 S0\nG1 X5 F100\nG1 X9 S500\nG0 X20\nM5\nM30\n", laser);
    ASSERT_EQ(program.motions.size(), 3U);
    EXPECT_FALSE(program.motions[0].on);
    EXPECT_TRUE(program.motions[1].on);
    EXPECT_FALSE(program.motions[2].on); // GRBL turns it off between cuts
    const auto other = UsualMachine(MachineKind::Laser, Controller::LinuxCnc);
    EXPECT_TRUE(Read("G0 Z0\nG0 X0 Y0\nM3 S5\nG0 X5\nM30\n", other).motions.back().on);
}

} // namespace
