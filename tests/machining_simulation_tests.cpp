#include "spark3d/machining/mill_check.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

namespace {

using namespace spark3d;
using namespace spark3d::machining;

const kernel::BoundingBox kBlock{{0.0, 0.0, -20.0}, {40.0, 30.0, 0.0}};
const std::string kStart = "G21 G90\nG0 Z5\nG0 X20 Y15\nM3 S10000\n"; // 4 lines

Tool Mill(ToolShape shape = ToolShape::Flat, double corner = 0.0) {
    Tool tool;
    tool.shape = shape;
    tool.corner = corner;
    return tool; // 6 mm wide, cuts 20 mm deep, 30 mm to the holder of 40 mm
}

/// A box as triangles
kernel::Triangles Box(const kernel::Vec3& a, const kernel::Vec3& b) {
    kernel::Triangles out;
    for (int i = 0; i < 8; ++i) {
        out.points.push_back({(i & 1) != 0 ? b.x : a.x, (i & 2) != 0 ? b.y : a.y, (i & 4) != 0 ? b.z : a.z});
    }
    out.corners = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4},
                   {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
    return out;
}

MillJob JobWith(const Tool& tool, double step = 0.25) {
    MillJob job;
    job.stock = FullBlock(kBlock, GridOver(kBlock, step));
    job.tools = {tool};
    job.lowest = -20.3;
    return job;
}

struct Outcome {
    std::vector<Issue> issues;
    Stock block;

    [[nodiscard]] bool Has(IssueKind kind, int line = -1) const {
        return std::any_of(issues.begin(), issues.end(), [&](const Issue& issue) {
            return issue.kind == kind && (line < 0 || issue.line == line);
        });
    }
    [[nodiscard]] double Top(double x, double y) const {
        const auto& grid = block.grid;
        return block.top[grid.At(static_cast<int>((x - grid.left) / grid.stepX), static_cast<int>((y - grid.front) / grid.stepY))];
    }
};

Outcome Simulate(const std::string& text, MillJob job) {
    Machine machine = UsualMachine(MachineKind::Mill, Controller::LinuxCnc);
    const auto program = Read(text, machine);
    EXPECT_FALSE(program.IsBlocked()) << program.issues.front().message;
    MillSimulation simulation(std::move(job));
    simulation.AdvanceTo(program, program.motions.size());
    return {simulation.Issues(), simulation.Block()};
}

double VolumeOf(const kernel::Triangles& mesh) {
    double sum = 0.0;
    for (const auto& c : mesh.corners) {
        const auto& a = mesh.points[c[0]];
        const auto& b = mesh.points[c[1]];
        const auto& d = mesh.points[c[2]];
        sum += a.x * (b.y * d.z - b.z * d.y) - a.y * (b.x * d.z - b.z * d.x) + a.z * (b.x * d.y - b.y * d.x);
    }
    return sum / 6.0;
}

TEST(MachiningSimulation, RemovesWhatEachToolShapeSweeps) {
    const double pi = std::numbers::pi;
    const std::string slot = kStart + "G1 Z-4 F100\nX30\nG0 Z5\nM5\nM30\n";
    const double whole = 40.0 * 30.0 * 20.0;
    // A slot with round ends: 10 mm long, 6 mm wide, 4 mm deep
    const auto flat = Simulate(slot, JobWith(Mill(), 0.1));
    EXPECT_TRUE(flat.issues.empty());
    EXPECT_NEAR(whole - flat.block.Volume(), 4.0 * (60.0 + pi * 9.0), 1.5);
    const auto ball = Simulate(slot, JobWith(Mill(ToolShape::Ball), 0.1));
    EXPECT_NEAR(whole - ball.block.Volume(), 10.0 * (6.0 + pi * 4.5) + pi * 9.0 + 2.0 * pi * 9.0, 1.5);
    const auto bull = Simulate(slot, JobWith(Mill(ToolShape::Bull, 1.0), 0.1));
    EXPECT_LT(whole - bull.block.Volume(), whole - flat.block.Volume());
    EXPECT_GT(whole - bull.block.Volume(), whole - ball.block.Volume());
    EXPECT_NEAR(bull.Top(25.0, 15.0), -4.0, 1e-5);
}

TEST(MachiningSimulation, SlopedMovesMatchManySmallSteps) {
    for (const auto& tool : {Mill(), Mill(ToolShape::Ball), Mill(ToolShape::Bull, 1.5)}) {
        const auto sloped = Simulate(kStart + "G1 X10 Y10 Z0 F100\nX28 Y21 Z-6\nG0 Z5\nM5\nM30\n", JobWith(tool));
        std::string steps = kStart + "G1 X10 Y10 Z0 F100\n";
        for (int i = 1; i <= 3000; ++i) { // Plunges close beside each other
            const double part = i / 3000.0;
            steps += "G0 Z2\nG0 X" + std::to_string(10.0 + 18.0 * part) + " Y" + std::to_string(10.0 + 11.0 * part) +
                     "\nG1 Z" + std::to_string(-6.0 * part) + "\n";
        }
        const auto stepped = Simulate(steps + "G0 Z5\nM5\nM30\n", JobWith(tool));
        double most = 0.0;
        int far = 0;
        for (std::size_t i = 0; i < sloped.block.top.size(); ++i) {
            const double off = std::abs(sloped.block.top[i] - stepped.block.top[i]);
            most = std::max(most, off);
            far += off > 0.01 ? 1 : 0;
        }
        // Only at the rim, where a step more or less decides whether the tool passes over the place
        EXPECT_LE(far, 25) << static_cast<int>(tool.shape) << ", most " << most;
    }
}

TEST(MachiningSimulation, FollowsArcs) {
    // A round pocket of 20 mm with an island of 8 mm
    const auto out = Simulate(kStart + "G0 X27 Y15\nG1 Z-3 F100\nG3 I-7 F500\nG0 Z5\nM5\nM30\n", JobWith(Mill(), 0.1));
    EXPECT_TRUE(out.issues.empty());
    EXPECT_NEAR(24000.0 - out.block.Volume(), 3.0 * std::numbers::pi * (100.0 - 16.0), 2.0);
    EXPECT_FLOAT_EQ(static_cast<float>(out.Top(20.05, 15.05)), 0.0F);
}

TEST(MachiningSimulation, FindsCutsIntoThePart) {
    auto job = JobWith(Mill());
    job.part = HeightsOver(Box({5.0, 5.0, -20.0}, {35.0, 25.0, -2.0}), job.stock.grid);
    EXPECT_TRUE(Simulate(kStart + "G1 Z-2 F100\nX30\nG0 Z5\nM5\nM30\n", job).issues.empty());
    const auto deep = Simulate(kStart + "G1 Z-2 F100\nX30 Z-2.1\nG0 Z5\nM5\nM30\n", job);
    EXPECT_TRUE(deep.Has(IssueKind::CutsPart, 6));
    EXPECT_FALSE(deep.Has(IssueKind::CutsPart, 5));
    // Beside the part, with the edge of the tool exactly on its wall, and then 0.2 mm into it
    EXPECT_TRUE(Simulate(kStart + "G0 X2 Y0\nG1 Z-19 F100\nY30\nG0 Z5\nM5\nM30\n", job).issues.empty());
    EXPECT_TRUE(Simulate(kStart + "G0 X2.2 Y0\nG1 Z-19 F100\nY30\nG0 Z5\nM5\nM30\n", job).Has(IssueKind::CutsPart, 7));
}

TEST(MachiningSimulation, FindsFastAndStandingToolsInMaterial) {
    const auto fast = Simulate(kStart + "G0 Z-1\nM5\nM30\n", JobWith(Mill()));
    EXPECT_TRUE(fast.Has(IssueKind::FastThroughMaterial, 5));
    const auto across = Simulate(kStart + "G1 Z-1 F100\nG0 X30\nG0 Z5\nM5\nM30\n", JobWith(Mill()));
    EXPECT_TRUE(across.Has(IssueKind::FastThroughMaterial, 6));
    EXPECT_FALSE(across.Has(IssueKind::FastThroughMaterial, 7)); // Straight out of its own hole
    const auto still = Simulate(kStart + "M5\nG1 Z-1 F100\nG0 Z5\nM30\n", JobWith(Mill()));
    EXPECT_TRUE(still.Has(IssueKind::SpindleOff, 6));
}

TEST(MachiningSimulation, FindsShankHolderAndTable) {
    Tool tool = Mill();
    tool.cutLength = 8.0;
    tool.reach = 12.0;
    EXPECT_TRUE(Simulate(kStart + "G1 Z-8 F100\nX25\nG0 Z5\nM5\nM30\n", JobWith(tool)).issues.empty());
    const auto shank = Simulate(kStart + "G1 Z-10 F100\nG0 Z5\nM5\nM30\n", JobWith(tool));
    EXPECT_TRUE(shank.Has(IssueKind::ShankTouches, 5));
    EXPECT_FALSE(shank.Has(IssueKind::HolderTouches));
    // In steps that the edges can cut, until the holder meets the block
    const auto holder = Simulate(kStart + "G1 Z-7 F100\nZ-13\nG0 Z5\nM5\nM30\n", JobWith(tool));
    EXPECT_TRUE(holder.Has(IssueKind::HolderTouches, 6));
    // Beside the block, the holder is still above it
    EXPECT_TRUE(Simulate(kStart + "G0 X-10\nG1 Z-13 F100\nG0 Z5\nM5\nM30\n", JobWith(tool)).Has(IssueKind::HolderTouches, 6));
    EXPECT_TRUE(Simulate(kStart + "G0 X-30\nG1 Z-13 F100\nG0 Z5\nM5\nM30\n", JobWith(tool)).issues.empty());
    EXPECT_TRUE(Simulate(kStart + "G0 X-30\nG1 Z-21 F100\nG0 Z5\nM5\nM30\n", JobWith(tool)).Has(IssueKind::CutsTable, 6));
}

TEST(MachiningSimulation, UsesTheToolThatTheProgramNames) {
    auto job = JobWith(Mill());
    job.tools.push_back(Mill());
    job.tools[1].number = 2;
    job.tools[1].diameter = 10.0;
    const std::string cut = "G43 H2\nG0 Z5\nG0 X20 Y15\nM3 S900\nG1 Z-1 F100\nG0 Z5\nM5\nM30\n";
    const auto out = Simulate("G21 G90\nT2 M6\n" + cut, job);
    EXPECT_TRUE(out.issues.empty());
    EXPECT_NEAR(out.Top(24.5, 15.0), -1.0, 1e-6);
    EXPECT_TRUE(Simulate("G21 G90\n" + cut, job).Has(IssueKind::UnknownTool));
    EXPECT_TRUE(Simulate("G21 G90\nT7 M6\n" + cut, job).Has(IssueKind::UnknownTool));
}

TEST(MachiningSimulation, GoesOnInPartsAndStops) {
    const auto program = Read(kStart + "G1 Z-2 F100\nX30\nY25\nX5\nG0 Z5\nM5\nM30\n",
                              UsualMachine(MachineKind::Mill, Controller::LinuxCnc));
    MillSimulation whole(JobWith(Mill()));
    MillSimulation parts(JobWith(Mill()));
    whole.AdvanceTo(program, program.motions.size());
    for (std::size_t i = 1; i <= program.motions.size(); ++i) {
        parts.AdvanceTo(program, i);
        EXPECT_EQ(parts.NextMotion(), i);
    }
    EXPECT_EQ(whole.Block().top, parts.Block().top);
    MillSimulation stopped(JobWith(Mill()));
    const std::atomic<bool> cancel{true};
    stopped.AdvanceTo(program, program.motions.size(), &cancel);
    EXPECT_EQ(stopped.NextMotion(), 0U);
}

TEST(MachiningSimulation, SaysHowMuchIsLeft) {
    auto job = JobWith(Mill());
    job.part = HeightsOver(Box({0.0, 0.0, -20.0}, {40.0, 30.0, -2.0}), job.stock.grid);
    EXPECT_NEAR(MillSimulation(job).MostLeft(), 2.0, 1e-5);
}

TEST(MachiningGrid, FillsTheBlockAndKeepsItsLimit) {
    const auto grid = GridOver(kBlock, 0.7);
    EXPECT_NEAR(grid.columns * grid.stepX, 40.0, 1e-9);
    EXPECT_NEAR(grid.rows * grid.stepY, 30.0, 1e-9);
    EXPECT_LE(GridOver({{0.0, 0.0, 0.0}, {3000.0, 1500.0, 20.0}}, 0.01).Count(), 2'510'000U);
    EXPECT_EQ(GridOver({}, 0.1).Count(), 0U);
    EXPECT_NEAR(FullBlock(kBlock, grid).Volume(), 24000.0, 0.01);
}

TEST(MachiningGrid, TurnsTheBlockOver) {
    const auto cut = Simulate(kStart + "G0 X10 Y5\nG1 Z-4 F100\nG0 Z5\nM5\nM30\n", JobWith(Mill()));
    const auto turned = TurnedOver(cut.block);
    EXPECT_NEAR(turned.Volume(), cut.block.Volume(), 1e-3);
    EXPECT_DOUBLE_EQ(turned.grid.front, -30.0);
    const auto at = turned.grid.At(40, static_cast<int>((-5.0 + 30.0) / turned.grid.stepY));
    EXPECT_FLOAT_EQ(turned.bottom[at], 4.0F);
    EXPECT_FLOAT_EQ(turned.top[at], 20.0F);
    EXPECT_EQ(TurnedOver(turned).top, cut.block.top);
}

TEST(MachiningGrid, MakesAClosedPictureOfTheBlock) {
    const auto full = MeshOf(FullBlock(kBlock, GridOver(kBlock, 0.5)), 0.2);
    EXPECT_NEAR(VolumeOf(full), 24000.0, 0.01);
    const auto cut = Simulate(kStart + "G1 Z-21 F100\nX30\nG0 Z5\nM5\nM30\n", [] {
        auto job = JobWith(Mill());
        job.tools.front().cutLength = 25.0;
        job.lowest = -22.0;
        return job;
    }());
    EXPECT_NEAR(VolumeOf(MeshOf(cut.block, 0.2)), cut.block.Volume(), 0.05);
}

} // namespace
