#include "spark3d/machining/flat_cut.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <string>

namespace {

using namespace spark3d;
using namespace spark3d::machining;
using kernel::FlatOutline;
using kernel::PathLoop;
using kernel::Vec2;
constexpr double kPi = std::numbers::pi;

PathLoop Polygon(const std::vector<Vec2>& corners) {
    PathLoop out;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        out.push_back({corners[i], corners[(i + 1) % corners.size()], {}, 0.0});
    }
    return out;
}

PathLoop Round(double u, double v, double radius, bool clockwise) {
    return {{{u + radius, v}, {u + radius, v}, {u, v}, (clockwise ? -2.0 : 2.0) * kPi}};
}

/// A plate of 60 x 40 mm with a hole of 16 mm
FlatOutline Plate() {
    return {Polygon({{0, 0}, {60, 0}, {60, 40}, {0, 40}}), {Round(20, 20, 8, true)}, 3.0, 2400 - 64 * kPi, true};
}

/// An angle with legs of 60 and 50 mm, 15 mm wide
FlatOutline Angle() {
    return {Polygon({{0, 0}, {60, 0}, {60, 15}, {15, 15}, {15, 50}, {0, 50}}), {}, 3.0, 60 * 15 + 35 * 15, true};
}

FlatOutline Ring() {
    return {Round(0, 0, 60, false), {Round(0, 0, 45, true)}, 3.0, kPi * (3600 - 2025), true};
}

std::vector<FlatOutline> OnSheet(const std::vector<FlatPart>& parts, const Nest& nest, int sheet) {
    std::vector<FlatOutline> out;
    for (const auto& placement : nest.placements) {
        if (placement.sheet == sheet) {
            out.push_back(Placed(parts[placement.part].outline, placement));
        }
    }
    return out;
}

FlatProcess ProcessFor(MachineKind kind) {
    FlatProcess process;
    if (kind == MachineKind::Mill) {
        process.tool.diameter = 4.0;
        process.tool.cutLength = 12.0;
    } else if (kind == MachineKind::Plasma) {
        process.kerf = 1.5;
        process.leadIn = 4.0;
        process.leadOut = 1.0;
        process.pierceTime = 0.5;
    }
    return process;
}

FlatJob JobFor(const std::vector<FlatOutline>& parts, const FlatProcess& process, MachineKind kind, const Sheet& sheet) {
    FlatJob job;
    job.sheet = sheet;
    job.parts = parts;
    job.width = process.Width(kind);
    if (kind == MachineKind::Mill) {
        job.tabHeight = process.tabs > 0 ? process.tabHeight : 0.0;
        job.below = process.below;
        job.cutLength = process.tool.cutLength;
    }
    return job;
}

bool Has(const FlatReview& review, IssueKind kind) {
    return std::any_of(review.issues.begin(), review.issues.end(), [&](const Issue& issue) { return issue.kind == kind; });
}

void ExpectClean(const FlatReview& review) {
    for (std::size_t i = 0; i < std::min<std::size_t>(review.issues.size(), 5); ++i) {
        const auto& issue = review.issues[i];
        ADD_FAILURE() << "line " << issue.line << ": " << issue.message << " at " << issue.at.x << " " << issue.at.y;
    }
}

const std::vector<FlatPart> kParts{{"Plate", Plate(), 5}, {"Angle", Angle(), 7}, {"Ring", Ring(), 1}};
const Sheet kSheet{400.0, 300.0, 3.0, 10.0, 8.0, 5};

TEST(MachiningFlat, GapIsWidenedOnlyWhenTheCutDoesNotFit) {
    FlatProcess process;
    process.tool.diameter = 6.0;
    process.kerf = 1.5;
    EXPECT_DOUBLE_EQ(GapFor(5.0, process, MachineKind::Mill), 7.0);
    EXPECT_DOUBLE_EQ(GapFor(6.0, process, MachineKind::Mill), 6.0);
    EXPECT_DOUBLE_EQ(GapFor(5.0, process, MachineKind::Plasma), 5.0);
    EXPECT_DOUBLE_EQ(GapFor(0.0, process, MachineKind::Laser), 2.5);
}

TEST(MachiningNest, KeepsMarginAndGapOnEachSheet) {
    const auto nest = NestParts(kParts, kSheet);
    EXPECT_EQ(nest.problem, "");
    EXPECT_EQ(nest.placements.size(), 13U);
    EXPECT_EQ(nest.sheets, 1);
    const auto parts = OnSheet(kParts, nest, 0);
    std::vector<std::vector<Vec2>> points;
    for (const auto& part : parts) {
        auto& own = points.emplace_back();
        auto loops = part.holes;
        loops.push_back(part.border);
        for (const auto& loop : loops) {
            for (const auto& piece : loop) {
                for (int i = 0; i < 200; ++i) {
                    own.push_back(piece.At(i / 200.0));
                    EXPECT_GE(std::min(own.back().u, own.back().v), 10.0 - 1e-6);
                    EXPECT_LE(own.back().u, 390.0 + 1e-6);
                    EXPECT_LE(own.back().v, 290.0 + 1e-6);
                }
            }
        }
    }
    double least = 1000.0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        for (std::size_t j = i + 1; j < points.size(); ++j) {
            for (const auto& a : points[i]) {
                for (const auto& b : points[j]) {
                    least = std::min(least, std::hypot(a.u - b.u, a.v - b.v));
                }
            }
        }
    }
    EXPECT_GE(least, 8.0);
    EXPECT_LT(least, 10.0);
}

TEST(MachiningNest, UsesHolesAndMoreSheets) {
    // The plate goes into the ring, because the sheet has no other room
    const Sheet small{130.0, 130.0, 3.0, 2.0, 4.0, 3};
    const std::vector<FlatPart> parts{{"Ring", Ring(), 1}, {"Plate", Plate(), 2}};
    const auto nest = NestParts(parts, small);
    ASSERT_EQ(nest.placements.size(), 3U);
    EXPECT_EQ(nest.placements[1].sheet, 0);
    EXPECT_EQ(nest.placements[2].sheet, 1);
    EXPECT_EQ(nest.sheets, 2);
}

TEST(MachiningNest, SaysWhatDoesNotFit) {
    const auto nest = NestParts({{"Ring", Ring(), 2}, {"Angle", Angle(), 3}}, {100.0, 100.0, 3.0, 5.0, 5.0, 2});
    EXPECT_EQ(nest.missing[0], 2);
    EXPECT_GE(nest.placements.size(), 2U);
    EXPECT_EQ(nest.missing[1] + static_cast<int>(nest.placements.size()), 3);
    EXPECT_NE(NestParts({}, kSheet).problem, "");
    EXPECT_NE(NestParts(kParts, {0.0, 100.0}).problem, "");
    EXPECT_NE(NestParts(kParts, {100.0, 100.0, 3.0, 50.0}).problem, "");
}

TEST(MachiningNest, KeepsTheGrain) {
    auto parts = kParts;
    for (auto& part : parts) {
        part.canTurn = false;
    }
    for (const auto& placement : NestParts(parts, kSheet).placements) {
        EXPECT_EQ(placement.quarters, 0);
    }
}

TEST(MachiningFlat, EveryKindOfMachineCutsThePartsOut) {
    const auto nest = NestParts(kParts, kSheet);
    const auto parts = OnSheet(kParts, nest, 0);
    for (const auto kind : {MachineKind::Laser, MachineKind::Plasma, MachineKind::Mill}) {
        for (const auto controller : {Controller::Grbl, Controller::LinuxCnc, Controller::Mach3}) {
            const auto machine = UsualMachine(kind, controller);
            const auto process = ProcessFor(kind);
            const auto paths = MakeFlatPaths(parts, process, machine, kSheet);
            EXPECT_EQ(paths.problem, "");
            EXPECT_TRUE(paths.notes.empty()) << paths.notes.front();
            const auto file = WriteFlatProgram(paths.motions, process, machine, {"Sheet 1", 54, 1.0});
            const auto review = ReviewFlatProgram(file.text, machine, JobFor(parts, process, kind, kSheet));
            SCOPED_TRACE(static_cast<int>(kind) * 10 + static_cast<int>(controller));
            ExpectClean(review);
            EXPECT_GT(review.cut, 1500.0);
            if (kind != MachineKind::Mill) {
                EXPECT_EQ(review.starts, 13 + 6); // Each outline and each hole
            }
            EXPECT_NE(file.text.find("G2 "), std::string::npos); // Arcs stay arcs
        }
    }
}

TEST(MachiningFlat, TabsHoldTheParts) {
    const std::vector<FlatOutline> parts{Placed(Plate(), {0, 0, 0, {50.0, 50.0}})};
    const auto machine = UsualMachine(MachineKind::Mill, Controller::Grbl);
    const auto process = ProcessFor(MachineKind::Mill);
    const auto paths = MakeFlatPaths(parts, process, machine, kSheet);
    const auto text = WriteFlatProgram(paths.motions, process, machine, {}).text;
    auto job = JobFor(parts, process, MachineKind::Mill, kSheet);
    ExpectClean(ReviewFlatProgram(text, machine, job));
    job.tabHeight = 0.0; // Nobody asked for tabs, so the part is not cut out
    EXPECT_TRUE(Has(ReviewFlatProgram(text, machine, job), IssueKind::NotCutOut));

    // Over the hole, the tool goes to its full depth everywhere. Around the plate, it lifts over four bridges.
    int over = 0;
    bool wasHigh = false;
    for (const auto& motion : Read(text, machine).motions) {
        const bool isHigh = !motion.rapid && std::abs(motion.to.z + 2.0) < 1e-6 && std::abs(motion.from.z + 2.0) < 1e-6;
        over += isHigh && !wasHigh ? 1 : 0;
        wasHigh = isHigh;
    }
    EXPECT_GE(over, 4);
}

/// The laser program for one plate, with a change that makes it wrong
FlatReview Faulty(const std::function<void(std::string&)>& change, const std::function<void(std::vector<FlatOutline>&)>& order = {}) {
    std::vector<FlatOutline> parts{Placed(Plate(), {0, 0, 0, {50.0, 50.0}})};
    const auto machine = UsualMachine(MachineKind::Laser, Controller::Grbl);
    const auto process = ProcessFor(MachineKind::Laser);
    auto text = WriteFlatProgram(MakeFlatPaths(parts, process, machine, kSheet).motions, process, machine, {}).text;
    const auto before = text;
    change(text);
    if (order) {
        order(parts);
    } else {
        EXPECT_NE(text, before);
    }
    return ReviewFlatProgram(text, machine, JobFor(parts, process, MachineKind::Laser, kSheet));
}

TEST(MachiningFlat, FindsFaults) {
    const auto replace = [](std::string from, std::string to) {
        return [from, to](std::string& text) {
            const auto at = text.find(from);
            ASSERT_NE(at, std::string::npos) << from << "\n" << text;
            text.replace(at, from.size(), to);
        };
    };
    const auto same = [](std::string&) {};
    ExpectClean(Faulty(same, [](auto&) {}));
    // The part lies elsewhere than the program thinks
    const auto moved = Faulty(same, [](auto& parts) { parts[0] = Placed(parts[0], {0, 0, 0, {0.15, 0.0}}); });
    EXPECT_TRUE(Has(moved, IssueKind::CutsPart));
    EXPECT_TRUE(Has(moved, IssueKind::NotCutOut));
    // One more hole that nothing cuts
    const auto forgotten = Faulty(same, [](auto& parts) { parts[0].holes.push_back(Round(95, 70, 4, true)); });
    EXPECT_TRUE(Has(forgotten, IssueKind::NotCutOut));
    // The outline comes first
    const auto early = Faulty([](std::string& text) {
        const auto first = text.find("M4");
        const auto second = text.find("M4", first + 1);
        const auto endOfFirst = text.find("M5", first) + 3;
        const auto endOfSecond = text.find("M5", second) + 3;
        const auto head = text.rfind("G0", first);
        text = text.substr(0, head) + "F1000\n" + text.substr(endOfFirst, endOfSecond - endOfFirst) + text.substr(head, endOfFirst - head) + "M30\n";
    });
    EXPECT_TRUE(Has(early, IssueKind::CutTooEarly));
    EXPECT_FALSE(Has(early, IssueKind::NotCutOut));
    // The outline is not closed
    EXPECT_TRUE(Has(Faulty([](std::string& text) {
                        const auto end = text.rfind("G1 ", text.rfind("M5"));
                        const auto last = text.rfind('\n', text.rfind("M5") - 2);
                        text.erase(std::max(end, last + 1), text.rfind("M5") - std::max(end, last + 1));
                    }),
                    IssueKind::NotCutOut));
    EXPECT_TRUE(Has(Faulty(replace("M30\n", "G0 X-20 Y100\nM4 S500\nG1 X20\nM5\nM30\n")), IssueKind::OffSheet));
    EXPECT_TRUE(Has(Faulty(replace("M30\n", "G0 X80 Y80\nM4 S500\nG1 X81\nM5\nM30\n")), IssueKind::CutsPart));
    EXPECT_TRUE(Has(Faulty(replace("S1000", "S2000")), IssueKind::SpindleSpeed));
}

TEST(MachiningFlat, FindsFaultsOfRouters) {
    const Sheet sheet = kSheet;
    const auto machine = UsualMachine(MachineKind::Mill, Controller::Grbl);
    const FlatJob job = [&] {
        FlatJob made = JobFor({}, ProcessFor(MachineKind::Mill), MachineKind::Mill, sheet);
        made.cutLength = 2.0;
        return made;
    }();
    const std::string start = "G21 G90\nG0 Z5\nG0 X20 Y20\nM3 S10000\n";
    const auto review = [&](const std::string& text) { return ReviewFlatProgram(start + text + "G0 Z5\nM5\nM30\n", machine, job); };
    EXPECT_FALSE(review("G1 Z-1 F100\nX50\n").IsBlocked());
    EXPECT_TRUE(Has(review("G0 Z-1\n"), IssueKind::FastThroughMaterial));
    EXPECT_TRUE(Has(review("G1 Z-1 F100\nG0 X50\n"), IssueKind::FastThroughMaterial));
    EXPECT_TRUE(Has(review("M5\nG1 Z-1 F100\n"), IssueKind::SpindleOff));
    EXPECT_TRUE(Has(review("G1 Z-4 F100\n"), IssueKind::CutsTable));
    EXPECT_TRUE(Has(review("G1 Z-2.5 F100\n"), IssueKind::ShankTouches));
}

TEST(MachiningFlat, SmallHolesStayClosedAndAreNamed) {
    auto part = Plate();
    part.holes.push_back(Round(45, 20, 0.05, true));
    const std::vector<FlatOutline> parts{Placed(part, {0, 0, 0, {50.0, 50.0}})};
    const auto machine = UsualMachine(MachineKind::Laser, Controller::Grbl);
    const auto process = ProcessFor(MachineKind::Laser);
    const auto paths = MakeFlatPaths(parts, process, machine, kSheet);
    EXPECT_EQ(paths.notes.size(), 1U);
    const auto review = ReviewFlatProgram(WriteFlatProgram(paths.motions, process, machine, {}).text, machine,
                                          JobFor(parts, process, MachineKind::Laser, kSheet));
    EXPECT_FALSE(review.IsBlocked());
    EXPECT_TRUE(Has(review, IssueKind::NotCutOut));
}

TEST(MachiningFlat, SaysWhatIsWrong) {
    const auto problem = [](MachineKind kind, const std::function<void(FlatProcess&)>& change, Sheet sheet = kSheet) {
        auto process = ProcessFor(kind);
        change(process);
        return ProblemOf(process, UsualMachine(kind, Controller::Grbl), sheet);
    };
    EXPECT_EQ(problem(MachineKind::Laser, [](FlatProcess&) {}), "");
    EXPECT_NE(problem(MachineKind::Laser, [](FlatProcess& p) { p.feed = 0.0; }), "");
    EXPECT_NE(problem(MachineKind::Laser, [](FlatProcess& p) { p.kerf = -1.0; }), "");
    EXPECT_NE(problem(MachineKind::Laser, [](FlatProcess& p) { p.passes = 0; }), "");
    EXPECT_NE(problem(MachineKind::Laser, [](FlatProcess& p) { p.leadIn = std::nan(""); }), "");
    EXPECT_NE(problem(MachineKind::Plasma, [](FlatProcess& p) { p.cutHeight = 9.0; }), "");
    EXPECT_NE(problem(MachineKind::Mill, [](FlatProcess& p) { p.tool.diameter = 10.0; }), ""); // Wider than the gap
    EXPECT_NE(problem(MachineKind::Mill, [](FlatProcess& p) { p.tabHeight = 3.0; }), "");
    EXPECT_NE(problem(MachineKind::Mill, [](FlatProcess& p) { p.stepdown = 0.0; }), "");
}

} // namespace
