#include "spark3d/bim/frame_solver.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <string>

using namespace spark3d::bim;

namespace {

/// IPE 200: 28.5 cm2, 1943 cm4, 142 cm4
SectionValues Ipe200() {
    SectionValues out;
    out.area = 28.5e-4;
    out.iy = 1943e-8;
    out.iz = 142e-8;
    out.torsion = 7e-8;
    return out;
}

constexpr double kE = 210e9;

struct Model {
    std::vector<FrameNode> nodes;
    std::vector<FrameBar> bars;

    std::size_t Node(double x, double z, std::array<bool, 6> held = {}) {
        nodes.push_back({{x, 0.0, z}, held});
        return nodes.size() - 1;
    }
    /// A bar in pieces, in the plane of X and Z. Returns the first new bar.
    std::size_t Line(std::size_t from, std::size_t to, int pieces, const SectionValues& section) {
        const std::size_t first = bars.size();
        const Vec3 a = nodes[from].at;
        const Vec3 b = nodes[to].at;
        std::size_t last = from;
        for (int i = 1; i <= pieces; ++i) {
            const double t = static_cast<double>(i) / pieces;
            const std::size_t next = i == pieces ? to : Node(a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t);
            bars.push_back({last, next, kE, 81e9, section, {0.0, 1.0, 0.0}});
            last = next;
        }
        return first;
    }
    [[nodiscard]] FrameLoad Even(double down) const { return {{}, std::vector<Vec3>(bars.size(), {0.0, 0.0, -down})}; }
};

constexpr std::array<bool, 6> kFixed{true, true, true, true, true, true};
constexpr std::array<bool, 6> kPinned{true, true, true, true, false, true}; // Free to turn in the plane only

} // namespace

TEST(FrameSolver, ACantileverAndASimpleBeamAreExact) {
    Model arm;
    const auto root = arm.Node(0, 0, kFixed);
    const auto tip = arm.Node(4, 0);
    arm.Line(root, tip, 3, Ipe200());
    FrameLoad load;
    load.nodes.resize(arm.nodes.size());
    load.nodes[tip] = {0, 5000, -10000, 0, 0, 0};
    const auto bent = SolveFrame(arm.nodes, arm.bars, {load, arm.Even(3000)});
    ASSERT_TRUE(bent) << bent.error;
    EXPECT_NEAR(bent.value[0].moves[tip][2], -1e4 * 64 / 3 / kE / 1943e-8, 1e-9);
    EXPECT_NEAR(bent.value[0].moves[tip][1], 5e3 * 64 / 3 / kE / 142e-8, 1e-9);
    EXPECT_NEAR(bent.value[0].reactions[root][2], 1e4, 1e-4);
    EXPECT_NEAR(std::abs(bent.value[0].bars[0].from[4]), 4e4, 1e-3);
    EXPECT_NEAR(std::abs(bent.value[0].bars[0].from[5]), 2e4, 1e-3);
    EXPECT_NEAR(bent.value[1].moves[tip][2], -3000.0 * 256 / 8 / kE / 1943e-8, 1e-9);
    EXPECT_NEAR(bent.value[1].reactions[root][2], 12000.0, 1e-4);

    Model beam;
    const auto left = beam.Node(0, 0, kPinned);
    const auto right = beam.Node(6, 0, kPinned);
    beam.Line(left, right, 4, Ipe200());
    const auto sagged = SolveFrame(beam.nodes, beam.bars, {beam.Even(5000)});
    ASSERT_TRUE(sagged) << sagged.error;
    EXPECT_NEAR(sagged.value[0].moves[3][2], -5.0 * 5000 * 1296 / 384 / kE / 1943e-8, 1e-9); // The third node is in the middle.
    EXPECT_NEAR(std::abs(sagged.value[0].bars[1].to[4]), 5000.0 * 36 / 8, 1e-3);
}

/// The formulas of Kleinlogel for a portal frame with hinged and with fixed feet, height h, span l, stiffness ratio
/// k = (I beam / I column) * (h / l). They leave out that the bars get shorter.
TEST(FrameSolver, PortalFramesAgreeWithThePublishedFormulas) {
    const double h = 4.0;
    const double l = 6.0;
    const double q = 10000.0;
    const double w = 8000.0;
    auto stiff = Ipe200();
    stiff.area = 1.0;
    auto beam = stiff;
    beam.iy = 2.0 * stiff.iy;
    const double k = 2.0 * h / l;
    for (const bool isFixed : {false, true}) {
        Model frame;
        const auto a = frame.Node(0, 0, isFixed ? kFixed : kPinned);
        const auto b = frame.Node(0, h);
        const auto c = frame.Node(l, h);
        const auto d = frame.Node(l, 0, isFixed ? kFixed : kPinned);
        frame.Line(a, b, 2, stiff);
        const auto top = frame.Line(b, c, 4, beam);
        frame.Line(c, d, 2, stiff);
        FrameLoad down{{}, std::vector<Vec3>(frame.bars.size())};
        for (std::size_t i = top; i < top + 4; ++i) {
            down.bars[i] = {0, 0, -q};
        }
        FrameLoad side;
        side.nodes.resize(frame.nodes.size());
        side.nodes[b][0] = w;
        const auto got = SolveFrame(frame.nodes, frame.bars, {down, side});
        ASSERT_TRUE(got) << got.error;
        const double corner = isFixed ? q * l * l / (6.0 * (k + 2.0)) : q * l * l / (4.0 * (2.0 * k + 3.0));
        const double thrust = isFixed ? 1.5 * corner / h : corner / h;
        EXPECT_NEAR(std::abs(got.value[0].bars[top].from[4]), corner, corner * 1e-3);
        EXPECT_NEAR(got.value[0].reactions[a][0], thrust, thrust * 1e-3);
        EXPECT_NEAR(got.value[0].reactions[d][0], -thrust, thrust * 1e-3);
        EXPECT_NEAR(got.value[0].reactions[a][2], q * l / 2.0, 1e-3);
        EXPECT_NEAR(std::abs(got.value[0].bars[top + 1].to[4]), q * l * l / 8.0 - corner, corner * 1e-3);
        // Pushed at the corner: half of the force goes into each foot.
        const double swayed = isFixed ? w * h / 2.0 * 3.0 * k / (6.0 * k + 1.0) : w * h / 2.0;
        EXPECT_NEAR(std::abs(got.value[1].bars[top].from[4]), swayed, swayed * 1e-3);
        EXPECT_NEAR(got.value[1].reactions[a][0] + got.value[1].reactions[d][0], -w, 1e-3);
        if (isFixed) {
            const double foot = w * h / 2.0 * (3.0 * k + 1.0) / (6.0 * k + 1.0);
            EXPECT_NEAR(std::abs(got.value[1].reactions[a][4]), foot, foot * 1e-3);
        }
    }
}

TEST(FrameSolver, HingesPassNoMoment) {
    Model beam;
    const auto left = beam.Node(0, 0, kFixed);
    const auto right = beam.Node(6, 0, kFixed);
    beam.Line(left, right, 4, Ipe200());
    beam.bars.front().isHingedFrom = true;
    beam.bars.back().isHingedTo = true;
    const auto got = SolveFrame(beam.nodes, beam.bars, {beam.Even(5000)});
    ASSERT_TRUE(got) << got.error;
    EXPECT_NEAR(got.value[0].bars.front().from[4], 0.0, 1e-3);
    EXPECT_NEAR(std::abs(got.value[0].bars[1].to[4]), 5000.0 * 36 / 8, 1e-2);
    // One single bar with two hinges carries its load to both ends.
    Model rod;
    rod.Line(rod.Node(0, 0, kFixed), rod.Node(3, 4, kFixed), 1, Ipe200());
    rod.bars.front().isHingedFrom = rod.bars.front().isHingedTo = true;
    const auto held = SolveFrame(rod.nodes, rod.bars, {rod.Even(100)});
    ASSERT_TRUE(held) << held.error;
    EXPECT_NEAR(held.value[0].reactions[0][2] + held.value[0].reactions[1][2], 500.0, 1e-6);
    EXPECT_NEAR(held.value[0].reactions[0][4], 0.0, 1e-6);
}

TEST(FrameSolver, SaysWhenTheFrameIsLoose) {
    Model frame;
    const auto a = frame.Node(0, 0, kPinned);
    const auto b = frame.Node(0, 3);
    const auto c = frame.Node(5, 3);
    const auto d = frame.Node(5, 0, kPinned);
    frame.Line(a, b, 1, Ipe200());
    frame.Line(b, c, 1, Ipe200());
    frame.Line(c, d, 1, Ipe200());
    frame.bars[1].isHingedFrom = frame.bars[1].isHingedTo = true;
    const auto got = SolveFrame(frame.nodes, frame.bars, {frame.Even(100)});
    EXPECT_FALSE(got);
    EXPECT_NE(got.error.find("move freely"), std::string::npos);
    EXPECT_FALSE(SolveFrame(frame.nodes, {{0, 0}}, {}));
}

TEST(FrameSolver, ALargeFrameIsQuick) {
    Model frame;
    std::vector<std::vector<std::size_t>> grid;
    for (int floor = 0; floor <= 20; ++floor) {
        auto& row = grid.emplace_back();
        for (int i = 0; i <= 30; ++i) {
            row.push_back(frame.Node(i * 5.0, floor * 3.0, floor == 0 ? kFixed : std::array<bool, 6>{}));
        }
    }
    for (std::size_t floor = 1; floor < grid.size(); ++floor) {
        for (std::size_t i = 0; i < grid[floor].size(); ++i) {
            frame.Line(grid[floor - 1][i], grid[floor][i], 2, Ipe200());
            if (i > 0) {
                frame.Line(grid[floor][i - 1], grid[floor][i], 4, Ipe200());
            }
        }
    }
    const auto got = SolveFrame(frame.nodes, frame.bars, {frame.Even(1000)});
    ASSERT_TRUE(got) << got.error;
    double sum = 0.0;
    for (const auto& reaction : got.value[0].reactions) {
        sum += reaction[2];
    }
    EXPECT_NEAR(sum, 1000.0 * (20 * 31 * 3 + 20 * 30 * 5), 1.0);
}
