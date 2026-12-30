#include "spark3d/machining/mill_check.hpp"
#include "spark3d/machining/mill_paths.hpp"
#include "spark3d/machining/program_writer.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <string>

namespace {

using namespace spark3d;
using namespace spark3d::machining;

/// The ground of a part, from a height for each place, with upright walls around it down to z = -20
kernel::Triangles Landscape(double width, double depth, int columns, int rows, const std::function<double(double, double)>& height) {
    kernel::Triangles out;
    const auto at = [&](int c, int r) { return static_cast<std::uint32_t>(r * (columns + 1) + c); };
    for (int r = 0; r <= rows; ++r) {
        for (int c = 0; c <= columns; ++c) {
            const double x = width * c / columns;
            const double y = depth * r / rows;
            out.points.push_back({x, y, height(x, y)});
        }
    }
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < columns; ++c) {
            out.corners.push_back({at(c, r), at(c + 1, r), at(c + 1, r + 1)});
            out.corners.push_back({at(c, r), at(c + 1, r + 1), at(c, r + 1)});
        }
    }
    const auto wall = [&](std::uint32_t a, std::uint32_t b) {
        const auto first = static_cast<std::uint32_t>(out.points.size());
        out.points.push_back({out.points[a].x, out.points[a].y, -20.0});
        out.points.push_back({out.points[b].x, out.points[b].y, -20.0});
        out.corners.push_back({first, first + 1, b});
        out.corners.push_back({first, b, a});
    };
    for (int c = 0; c < columns; ++c) {
        wall(at(c, 0), at(c + 1, 0));
        wall(at(c + 1, rows), at(c, rows));
    }
    for (int r = 0; r < rows; ++r) {
        wall(at(columns, r), at(columns, r + 1));
        wall(at(0, r + 1), at(0, r));
    }
    return out;
}

/// An upright prism with a flat top, on top of what is there already
void AddPrism(kernel::Triangles& mesh, const std::vector<kernel::Vec2>& outline, double bottom, double top) {
    const auto first = static_cast<std::uint32_t>(mesh.points.size());
    const auto count = static_cast<std::uint32_t>(outline.size());
    for (const auto& p : outline) {
        mesh.points.push_back({p.u, p.v, bottom});
        mesh.points.push_back({p.u, p.v, top});
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t j = (i + 1) % count;
        mesh.corners.push_back({first + 2 * i, first + 2 * j, first + 2 * j + 1});
        mesh.corners.push_back({first + 2 * i, first + 2 * j + 1, first + 2 * i + 1});
        if (i > 0 && i + 1 < count) {
            mesh.corners.push_back({first + 1, first + 2 * i + 1, first + 2 * j + 1});
        }
    }
}

std::vector<kernel::Vec2> Circle(double x, double y, double radius, int count = 90) {
    std::vector<kernel::Vec2> out;
    for (int i = 0; i < count; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / count;
        out.push_back({x + radius * std::cos(angle), y + radius * std::sin(angle)});
    }
    return out;
}

/// A plate with a round boss, a square one and a gentle hill
kernel::Triangles Plate() {
    auto mesh = Landscape(60.0, 40.0, 60, 40, [](double x, double y) {
        const double away = std::hypot(x - 45.0, y - 12.0);
        return -12.0 + (away < 9.0 ? 2.0 * (1.0 + std::cos(away / 9.0 * std::numbers::pi)) : 0.0);
    });
    AddPrism(mesh, Circle(15.0, 20.0, 8.0), -12.0, -2.0);
    AddPrism(mesh, {{38.0, 26.0}, {52.0, 26.0}, {52.0, 34.0}, {38.0, 34.0}}, -12.0, -5.0);
    return mesh;
}

Tool Mill(int number, double diameter, ToolShape shape, double corner = 0.0) {
    Tool tool;
    tool.number = number;
    tool.diameter = diameter;
    tool.shape = shape;
    tool.corner = corner;
    tool.cutLength = 22.0;
    tool.reach = 35.0;
    return tool;
}

Operation Step(OperationKind kind, int tool, double stepover, double stepdown, double allowance) {
    Operation out;
    out.kind = kind;
    out.tool = tool;
    out.stepover = stepover;
    out.stepdown = stepdown;
    out.allowance = allowance;
    return out;
}

const kernel::BoundingBox kBlock{{-3.0, -3.0, -20.0}, {63.0, 43.0, 0.0}};

MillTask TaskWith(kernel::Triangles part, std::vector<Operation> operations) {
    MillTask task;
    task.part = std::move(part);
    task.stock = FullBlock(kBlock, GridOver(kBlock, 0.4));
    task.floor = -20.0;
    task.tools = {Mill(1, 6.0, ToolShape::Flat), Mill(2, 3.0, ToolShape::Ball), Mill(3, 6.0, ToolShape::Bull, 1.0)};
    task.operations = std::move(operations);
    return task;
}

struct Result {
    MillPaths paths;
    std::vector<ProgramFile> files;
    MillReview review;
};

/// Plans, writes and checks on a finer block than the planning uses
Result Make(const MillTask& task, const Machine& machine) {
    Result out;
    out.paths = MakeMillPaths(task);
    EXPECT_EQ(out.paths.problem, "");
    out.files = WriteMillPrograms(out.paths.paths, task.operations, task.tools, machine, {"Plate", 54, 1.0});
    MillJob job;
    job.stock = FullBlock(kBlock, GridOver(kBlock, 0.17));
    job.part = HeightsOver(task.part, job.stock.grid);
    job.tools = task.tools;
    job.lowest = task.floor - 0.01;
    out.review = ReviewMillPrograms(out.files, machine, job);
    return out;
}

void ExpectClean(const MillReview& review) {
    EXPECT_FALSE(review.IsBlocked());
    for (std::size_t i = 0; i < std::min<std::size_t>(review.issues.size(), 5); ++i) {
        const auto& issue = review.issues[i];
        ADD_FAILURE() << "line " << issue.line << ": " << issue.message << " at " << issue.at.x << " " << issue.at.y << " " << issue.at.z;
    }
}

Machine Router(Controller controller = Controller::Grbl) {
    return UsualMachine(MachineKind::Mill, controller);
}

TEST(MachiningMill, RoughingLeavesItsAllowance) {
    for (const int tool : {1, 3}) {
        const auto made = Make(TaskWith(Plate(), {Step(OperationKind::Roughing, tool, 2.7, 3.0, 0.4)}), Router());
        ExpectClean(made.review);
        const auto& stock = made.review.stock;
        const auto part = HeightsOver(Plate(), stock.grid);
        double least = 100.0;
        double onFlats = 0.0;
        for (std::size_t i = 0; i < part.size(); ++i) {
            if (part[i] != kNoHeight) {
                least = std::min(least, static_cast<double>(stock.top[i] - part[i]));
            }
        }
        const auto at = [&](double x, double y) {
            return stock.grid.At(static_cast<int>((x + 3.0) / stock.grid.stepX), static_cast<int>((y + 3.0) / stock.grid.stepY));
        };
        for (const auto& [x, y] : {std::pair{15.0, 20.0}, std::pair{45.0, 30.0}, std::pair{30.0, 5.0}}) {
            onFlats = std::max(onFlats, static_cast<double>(stock.top[at(x, y)] - part[at(x, y)]));
        }
        EXPECT_GT(least, 0.35) << tool;
        EXPECT_NEAR(onFlats, 0.4, 0.01) << tool; // A level meets each flat face
    }
}

TEST(MachiningMill, AllOperationsTogetherFinishThePart) {
    auto task = TaskWith(Plate(), {Step(OperationKind::Roughing, 1, 2.7, 3.0, 0.3), Step(OperationKind::Waterline, 2, 0.0, 0.5, 0.0),
                                   Step(OperationKind::Raster, 2, 0.3, 0.0, 0.0)});
    task.operations[2].angle = 30.0;
    const auto made = Make(task, Router());
    ExpectClean(made.review);
    EXPECT_EQ(made.paths.paths.size(), 3U);
    ASSERT_EQ(made.files.size(), 2U); // GRBL cannot change tools
    EXPECT_EQ(made.files[0].tools, std::vector<int>{1});
    EXPECT_EQ(made.files[1].tools, std::vector<int>{2});
    EXPECT_GT(made.review.seconds, 60.0);
    // Everywhere but in the corners that a ball of 3 mm cannot reach
    const auto& stock = made.review.stock;
    const auto part = HeightsOver(task.part, stock.grid);
    std::size_t thick = 0;
    std::size_t all = 0;
    for (std::size_t i = 0; i < part.size(); ++i) {
        if (part[i] != kNoHeight) {
            ++all;
            thick += stock.top[i] - part[i] > 0.06F ? 1 : 0;
        }
    }
    EXPECT_LT(static_cast<double>(thick) / static_cast<double>(all), 0.07);
    EXPECT_LT(made.review.mostLeft, 1.6);
}

TEST(MachiningMill, OneFileWhenTheMachineChangesTools) {
    const auto task = TaskWith(Plate(), {Step(OperationKind::Roughing, 1, 3.0, 4.0, 0.3), Step(OperationKind::Raster, 2, 0.8, 0.0, 0.0)});
    for (const auto controller : {Controller::LinuxCnc, Controller::Mach3}) {
        const auto made = Make(task, Router(controller));
        ExpectClean(made.review);
        ASSERT_EQ(made.files.size(), 1U);
        EXPECT_NE(made.files[0].text.find("T2 M6\nG43 H2\n"), std::string::npos);
        EXPECT_EQ(made.files[0].text.find("G64 P0.005") != std::string::npos, controller == Controller::LinuxCnc);
    }
}

TEST(MachiningMill, GoesDownSlantedIntoClosedPockets) {
    kernel::Triangles pocket;
    AddPrism(pocket, {{0.0, 0.0}, {60.0, 0.0}, {60.0, 40.0}, {0.0, 40.0}}, -20.0, -15.0);
    AddPrism(pocket, {{0.0, 0.0}, {60.0, 0.0}, {60.0, 10.0}, {0.0, 10.0}}, -20.0, 0.0);
    AddPrism(pocket, {{0.0, 30.0}, {60.0, 30.0}, {60.0, 40.0}, {0.0, 40.0}}, -20.0, 0.0);
    AddPrism(pocket, {{0.0, 10.0}, {15.0, 10.0}, {15.0, 30.0}, {0.0, 30.0}}, -20.0, 0.0);
    AddPrism(pocket, {{45.0, 10.0}, {60.0, 10.0}, {60.0, 30.0}, {45.0, 30.0}}, -20.0, 0.0);
    const auto task = TaskWith(pocket, {Step(OperationKind::Roughing, 1, 2.5, 2.5, 0.0)});
    const auto made = Make(task, Router());
    ExpectClean(made.review);
    // Straight down, the tool only goes through air
    Program program;
    program.motions = made.paths.paths[0].motions;
    MillJob job;
    job.stock = FullBlock(kBlock, GridOver(kBlock, 0.5));
    job.tools = task.tools;
    job.lowest = task.floor;
    MillSimulation simulation(job);
    double most = 0.0;
    for (std::size_t i = 0; i < program.motions.size(); ++i) {
        const auto& motion = program.motions[i];
        const double before = simulation.Block().Volume();
        simulation.AdvanceTo(program, i + 1);
        const double flat = std::hypot(motion.to.x - motion.from.x, motion.to.y - motion.from.y);
        if (motion.to.z < motion.from.z && flat < 10.0 * (motion.from.z - motion.to.z)) {
            most = std::max(most, before - simulation.Block().Volume());
        }
    }
    EXPECT_LT(most, 3.0); // mm3. A plunge to the next level would be 70
    EXPECT_NEAR(made.review.mostLeft, 15.0, 0.2); // In the corners of the pocket, and on the thin walls at the rim
}

TEST(MachiningMill, SaysWhatIsWrong) {
    const auto problem = [](const std::function<void(MillTask&)>& change) {
        auto task = TaskWith(Plate(), {Step(OperationKind::Roughing, 1, 3.0, 4.0, 0.0)});
        change(task);
        return MakeMillPaths(task).problem;
    };
    EXPECT_NE(problem([](MillTask& t) { t.part = {}; }), "");
    EXPECT_NE(problem([](MillTask& t) { t.stock = {}; }), "");
    EXPECT_NE(problem([](MillTask& t) { t.operations[0].tool = 9; }), "");
    EXPECT_NE(problem([](MillTask& t) { t.operations[0].active = false; }), "");
    EXPECT_NE(problem([](MillTask& t) { t.operations[0].stepover = 0.0; }), "");
    EXPECT_NE(problem([](MillTask& t) { t.operations[0].stepover = 7.0; }), "");
    EXPECT_NE(problem([](MillTask& t) { t.operations[0].stepdown = 1.0e-9; }), "");
    EXPECT_NE(problem([](MillTask& t) { t.operations[0].stepdown = 30.0; }), "");
    EXPECT_NE(problem([](MillTask& t) { t.operations[0].feed = std::nan(""); }), "");
    EXPECT_NE(problem([](MillTask& t) { t.operations[0].allowance = -1.0; }), "");
    EXPECT_NE(problem([](MillTask& t) { t.tools[0].diameter = 0.0; }), "");
}

TEST(MachiningMill, StopsWhenCanceled) {
    const std::atomic<bool> cancel{true};
    const auto paths = MakeMillPaths(TaskWith(Plate(), {Step(OperationKind::Raster, 2, 0.1, 0.0, 0.0)}), &cancel);
    EXPECT_TRUE(paths.paths.empty());
}

TEST(MachiningMill, WritesTextThatEveryMachineCanRead) {
    auto task = TaskWith(Plate(), {Step(OperationKind::Roughing, 1, 3.0, 6.0, 0.0)});
    const auto paths = MakeMillPaths(task);
    const auto files = WriteMillPrograms(paths.paths, task.operations, task.tools, Router(), {"Gr\xC3\xB6\xC3\x9F" "e (1)/..\n2", 55, 0.0});
    ASSERT_EQ(files.size(), 1U);
    EXPECT_EQ(files[0].name.find_first_of("/()\n"), std::string::npos);
    EXPECT_NE(files[0].text.find("\nG55\n"), std::string::npos);
    EXPECT_TRUE(std::all_of(files[0].text.begin(), files[0].text.end(), [](char c) { return c == '\n' || (c >= ' ' && c < 127); }));
    EXPECT_FALSE(Read(files[0].text, Router()).IsBlocked());
}

} // namespace
