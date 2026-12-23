#include "air_solver.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/simulation/report.hpp"
#include "spark3d/simulation/run_study.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::simulation;
using kernel::KernelAdapter;
using kernel::Vec3;

// --- The air alone, against published cases ---

constexpr double kDeep = 1000.0; // m. One cell of this depth makes a case flat, because walls so far away do nothing.

/// Smaller cells at both ends
std::vector<double> Walls(double low, double high, int count, double tight = 1.8) {
    std::vector<double> out;
    for (int i = 0; i <= count; ++i) {
        out.push_back(low + 0.5 * (high - low) * (1.0 + std::tanh(tight * (2.0 * i / count - 1.0)) / std::tanh(tight)));
    }
    return out;
}
std::vector<double> Even(double low, double high, int count) {
    std::vector<double> out;
    for (int i = 0; i <= count; ++i) {
        out.push_back(low + (high - low) * i / count);
    }
    return out;
}
AirProblem Closed(std::vector<double> x, std::vector<double> z) {
    AirProblem p;
    p.grid.lines = {std::move(x), {0.0, kDeep}, std::move(z)};
    p.grid.solid.assign(p.grid.Cells(), -1);
    for (auto& axis : p.sides) {
        axis = {AirSide::Wall, AirSide::Wall};
    }
    return p;
}

/// Nusselt number at the warm wall of a square full of air, with the other side cold.
double WarmSquare(double rayleigh, bool& settled) {
    constexpr int kCount = 32;
    constexpr double kSize = 0.05;
    auto p = Closed(Walls(0.0, kSize, kCount), Walls(0.0, kSize, kCount));
    p.wall[0] = {26.0, 24.0};
    p.conductivity = p.viscosity * p.heatCapacity / 0.71;
    const double spread = p.viscosity / p.density;
    p.gravity = {0.0, 0.0, -rayleigh * spread * spread / 0.71 / (2.0 / 298.15 * kSize * kSize * kSize)};
    p.iterations = 3000;
    const auto s = SolveAir(p);
    settled = s.settled;
    double heat = 0.0;
    for (std::size_t k = 0; k < p.grid.Count(2); ++k) {
        heat += (p.grid.lines[2][k + 1] - p.grid.lines[2][k]) * p.conductivity * (26.0 - s.temperature[p.grid.At(0, 0, k)]) / (0.5 * p.grid.lines[0][1]);
    }
    return heat / (2.0 * p.conductivity);
}

TEST(AirSolverTest, WarmAirRisesInASquareAsInTheBenchmark) {
    // De Vahl Davis, 1983
    for (const auto& [rayleigh, nusselt] : {std::pair{1.0e3, 1.118}, std::pair{1.0e4, 2.243}, std::pair{1.0e5, 4.519}, std::pair{1.0e6, 8.800}}) {
        bool settled = false;
        EXPECT_NEAR(WarmSquare(rayleigh, settled), nusselt, 0.02 * nusselt) << rayleigh;
        EXPECT_TRUE(settled) << rayleigh;
    }
}

TEST(AirSolverTest, ASlidingLidTurnsTheAirBelowIt) {
    auto p = Closed(Walls(0.0, 1.0, 32), Walls(0.0, 1.0, 32));
    p.gravity = {};
    p.density = 1.0;
    p.viscosity = 0.01;
    p.wallSpeed[2][1] = {1.0, 0.0, 0.0};
    const auto s = SolveAir(p);
    double back = 0.0;
    for (std::size_t k = 0; k < 32; ++k) {
        back = std::min(back, 0.5 * (s.velocity[p.grid.At(15, 0, k)].x + s.velocity[p.grid.At(16, 0, k)].x));
    }
    EXPECT_TRUE(s.settled);
    EXPECT_NEAR(back, -0.2109, 0.004); // Ghia, Ghia and Shin, 1982, for a Reynolds number of 100
}

TEST(AirSolverTest, AirBetweenPlatesTakesTheHeatOfTheTextbook) {
    auto p = Closed(Even(0.0, 0.4, 60), Walls(0.0, 0.01, 16));
    p.gravity = {};
    p.wind = {0.5, 0.0, 0.0};
    p.sides[0] = {AirSide::Inflow, AirSide::Open};
    p.wall[2] = {40.0, 40.0};
    const auto s = SolveAir(p);
    ASSERT_TRUE(s.settled);
    const double drop = (s.pressure[p.grid.At(36, 0, 8)] - s.pressure[p.grid.At(54, 0, 8)]) / 0.12;
    const double expected = 12.0 * p.viscosity * 0.5 / 1.0e-4;
    EXPECT_NEAR(drop, expected, 0.03 * expected);
    double flow = 0.0;
    double warm = 0.0;
    for (std::size_t k = 0; k < 16; ++k) {
        const double part = (p.grid.lines[2][k + 1] - p.grid.lines[2][k]) * s.velocity[p.grid.At(18, 0, k)].x;
        flow += part;
        warm += part * s.temperature[p.grid.At(18, 0, k)];
    }
    const double heat = p.conductivity * (40.0 - s.temperature[p.grid.At(18, 0, 0)]) / (0.5 * p.grid.lines[2][1]);
    EXPECT_NEAR(heat * 0.02 / p.conductivity / (40.0 - warm / flow), 7.541, 0.15);
    EXPECT_NEAR(s.carriedAway, -s.throughWalls, 0.02 * s.carriedAway);
}

TEST(AirSolverTest, EddiesRaiseTheFrictionBetweenPlates) {
    auto p = Closed(Even(0.0, 1.5, 60), Walls(0.0, 0.02, 24, 1.6));
    p.gravity = {};
    p.wind = {10.0, 0.0, 0.0};
    p.sides[0] = {AirSide::Inflow, AirSide::Open};
    p.turbulent = true;
    const auto s = SolveAir(p);
    ASSERT_TRUE(s.settled);
    const double drop = (s.pressure[p.grid.At(42, 0, 12)] - s.pressure[p.grid.At(54, 0, 12)]) / 0.3;
    const double friction = drop * 0.04 / (0.5 * p.density * 100.0);
    const double reynolds = p.density * 10.0 * 0.04 / p.viscosity;
    const double expected = std::pow(0.79 * std::log(reynolds) - 1.64, -2.0); // Petukhov
    EXPECT_NEAR(friction, expected, 0.12 * expected);
}

TEST(AirSolverTest, HeatGoesThroughSolidsAndOutAsRadiation) {
    // A slab in a gap without moving air: warm below, and it can only radiate upward.
    AirProblem p;
    p.grid.lines = {std::vector{0.0, kDeep}, std::vector{0.0, kDeep}, Even(0.0, 0.02, 10)};
    p.grid.solid.assign(10, 0);
    p.materials = {{{50.0, 50.0, 0.5}, 0.8}};
    p.grid.lines[2].push_back(0.021);
    p.grid.solid.push_back(-1);
    for (auto& axis : p.sides) {
        axis = {AirSide::Wall, AirSide::Wall};
    }
    p.sides[2][1] = AirSide::Open;
    p.gravity = {};
    p.conductivity = 1.0e-9; // Leaves radiation alone
    p.heat.assign(11, 0.0);
    p.heat[0] = 500.0 * kDeep * kDeep;
    const auto s = SolveAir(p);
    const double surface = std::pow(500.0 / (0.8 * 5.670374e-8) + std::pow(298.15, 4), 0.25) - 273.15;
    EXPECT_NEAR(s.temperature[0], surface + 500.0 * 0.019 / 0.5, 0.05);
    EXPECT_NEAR(s.radiated, 500.0 * kDeep * kDeep, 0.001 * 500.0 * kDeep * kDeep);
}

// --- Whole studies ---

kernel::Shape Box(double x, double y, double z, double sx, double sy, double sz) {
    return KernelAdapter::MakeBox(sx, sy, sz, {x, y, z}).value;
}

kernel::Shape Cut(const kernel::Shape& from, const kernel::Shape& what) {
    return KernelAdapter::Boolean(from, what, kernel::BooleanOp::Cut).value;
}

Material Of(double conductivity, double across = 0.0) {
    Material m;
    m.name = "Test";
    m.densityKgM3 = 1900.0;
    m.conductivityWmK = conductivity;
    m.acrossWmK = across;
    return m;
}

/// A board of 100 x 80 x 1.6 mm with a chip of 14 x 14 x 1.4 mm that makes 2 W.
RunRequest BoardWithChip() {
    RunRequest r;
    r.study.kind = StudyKind::Cooling;
    r.study.bodyId = "board";
    r.study.material = Of(15.0, 0.3);
    r.study.others = {{"chip", Of(10.0)}};
    r.shape = Box(0, 0, 0, 100, 80, 1.6);
    r.others = {Box(43, 33, 1.6, 14, 14, 1.4)};
    r.names = {"Board", "U1"};
    Load heat;
    heat.id = 1;
    heat.name = "U1";
    heat.kind = LoadKind::HeatSource;
    heat.magnitude = 2.0;
    heat.bodyId = "chip";
    r.study.loads = {heat};
    r.study.elementSize = 2.5; // Quick. The temperatures are within two degrees of those with small cells.
    r.study.elementSize = 2.5; // Quick. The temperatures are within a degree of those with small cells.
    return r;
}

Load Wind(double speed, Vec3 along = {1.0, 0.0, 0.0}) {
    Load wind;
    wind.id = 2;
    wind.name = "Wind 1";
    wind.kind = LoadKind::Wind;
    wind.magnitude = speed;
    wind.along = LoadDirection::Vector;
    wind.direction = along;
    return wind;
}

TEST(CoolingStudyTest, MovingAirCoolsAChipBetterThanStillAir) {
    auto r = BoardWithChip();
    const auto still = RunStudy(r);
    ASSERT_TRUE(still) << still.error;
    const auto& a = *still.value.cooling;
    r.study.loads.push_back(Wind(2.0));
    const auto windy = RunStudy(r);
    ASSERT_TRUE(windy) << windy.error;
    const auto& b = *windy.value.cooling;
    for (const auto* c : {&a, &b}) {
        EXPECT_TRUE(c->settled);
        EXPECT_NEAR(c->watts, 2.0, 1.0e-9);
        EXPECT_NEAR(c->carriedAway + c->radiated, 2.0, 0.04); // All heat gets out.
        EXPECT_GT(c->parts[1].hottest, c->parts[0].average);
    }
    EXPECT_LT(b.parts[1].hottest, a.parts[1].hottest - 5.0);
    // The average of the board, by hand: about 10 W/(m2 K) with radiation in still air, on both sides
    EXPECT_NEAR(a.parts[0].average - 25.0, 2.0 / (2.0 * 0.008 * 10.5), 3.0);
    EXPECT_EQ(still.value.spots.size(), 1U);
    EXPECT_NEAR(still.value.spots[0].celsius, a.parts[1].hottest, 1.0e-9);
}

/// A closed case around the board with a round fan opening in one wall and a slot in the opposite one.
RunRequest BoardInCase(double cubicMetersPerHour) {
    auto r = BoardWithChip();
    auto shell = Cut(Box(-12, -12, -12, 124, 104, 44), Box(-10, -10, -10, 120, 100, 40));
    shell = Cut(shell, KernelAdapter::MakeCylinder(12.0, 10.0, {{-15.0, 40.0, 10.0}, {1.0, 0.0, 0.0}}).value);
    shell = Cut(shell, Box(105, 10, 0, 10, 60, 10));
    r.study.others.push_back({"case", Of(0.2)});
    r.others.push_back(shell);
    r.names.push_back("Case");
    Load fan;
    fan.id = 3;
    fan.name = "Fan 1";
    fan.kind = LoadKind::Fan;
    fan.magnitude = cubicMetersPerHour;
    fan.along = LoadDirection::Vector;
    fan.direction = {1.0, 0.0, 0.0};
    fan.at = {-10.0, 40.0, 10.0};
    fan.diameter = 24.0;
    r.study.loads.push_back(fan);
    return r;
}

TEST(CoolingStudyTest, AFanBlowsItsVolumeThroughACase) {
    const auto found = RunStudy(BoardInCase(5.0));
    ASSERT_TRUE(found) << found.error;
    const auto& c = *found.value.cooling;
    const auto& air = c.air;
    // What passes the middle of the case is what the fan moves.
    const double middle = 80.0;
    std::size_t i = 0;
    while (air.lines[0][i + 1] < middle) {
        ++i;
    }
    double flow = 0.0;
    for (std::size_t k = 0; k < air.Count(2); ++k) {
        for (std::size_t j = 0; j < air.Count(1); ++j) {
            const double y = 0.5 * (air.lines[1][j] + air.lines[1][j + 1]);
            const double z = 0.5 * (air.lines[2][k] + air.lines[2][k + 1]);
            if (y > -10.0 && y < 90.0 && z > -10.0 && z < 30.0) {
                flow += air.velocity[air.At(i, j, k)].x * (air.lines[1][j + 1] - air.lines[1][j]) * (air.lines[2][k + 1] - air.lines[2][k]) * 1.0e-6;
            }
        }
    }
    EXPECT_NEAR(flow * 3600.0, 5.0, 0.1);
    EXPECT_NEAR(c.carriedAway + c.radiated, 2.0, 0.06);
    EXPECT_TRUE(c.turbulent);
    EXPECT_TRUE(c.settled);
}

TEST(CoolingStudyTest, ASpotWarmsTheSideThatItIsOn) {
    auto r = BoardWithChip();
    r.study.others.clear();
    r.others.clear();
    for (const auto& face : KernelAdapter::EnumerateFaces(r.shape)) {
        if (face.normal.z > 0.9) {
            r.faceIndices["top"] = face.index;
        }
    }
    auto& spot = r.study.loads.front();
    spot.kind = LoadKind::HeatSpot;
    spot.bodyId.clear();
    spot.faceIds = {"top"};
    spot.at = {80.0, 40.0, 1.6};
    spot.diameter = 12.0;
    const auto found = RunStudy(r);
    ASSERT_TRUE(found) << found.error;
    const auto& temperature = found.value.steps.front().temperature;
    ASSERT_EQ(temperature.size(), found.value.mesh.nodes.size());
    const auto hottest = static_cast<std::size_t>(std::ranges::max_element(temperature) - temperature.begin());
    const Vec3& at = found.value.mesh.nodes[hottest];
    EXPECT_NEAR(at.x, 80.0, 4.0);
    EXPECT_NEAR(at.y, 40.0, 4.0);
    EXPECT_NEAR(at.z, 1.6, 1.0e-6);
    ASSERT_EQ(found.value.spots.size(), 1U);
    EXPECT_NEAR(found.value.spots[0].celsius, temperature[hottest], 2.0);
    EXPECT_NEAR(found.value.cooling->carriedAway + found.value.cooling->radiated, 2.0, 0.04);
}

TEST(CoolingStudyTest, ShowsTheAirInCutsAndLines) {
    auto r = BoardWithChip();
    r.study.loads.push_back(Wind(1.0));
    r.study.air.limit = 40.0;
    const auto found = RunStudy(r);
    ASSERT_TRUE(found) << found.error;
    const auto& air = found.value.cooling->air;
    const auto cut = SliceAir(air, 1, 40.0, AirQuantity::Temperature);
    ASSERT_FALSE(cut.points.empty());
    ASSERT_EQ(cut.points.size(), cut.values.size());
    const auto [low, high] = std::ranges::minmax(cut.values);
    EXPECT_NEAR(low, 25.0, 0.5);
    EXPECT_GT(high, 30.0);
    EXPECT_LT(high, found.value.cooling->parts[1].hottest);
    for (const auto& t : cut.triangles) { // None lies in the board.
        double x = 0.0;
        double z = 0.0;
        for (const int n : t) {
            x += cut.points[static_cast<std::size_t>(n)].x / 3.0;
            z += cut.points[static_cast<std::size_t>(n)].z / 3.0;
        }
        EXPECT_FALSE(x > 0.01 && x < 99.99 && z > 0.01 && z < 1.59);
    }
    const auto parts = SliceParts(air, 1, 40.0);
    ASSERT_FALSE(parts.points.empty());
    const auto [cool, hot] = std::ranges::minmax(parts.values);
    EXPECT_GT(cool, 25.0);
    EXPECT_NEAR(hot, found.value.cooling->parts[1].hottest, 2.0);
    for (const auto& p : parts.points) { // The board and the chip on it
        EXPECT_TRUE(p.x > -0.01 && p.x < 100.01 && p.z > -0.01 && p.z < 10.0);
    }
    EXPECT_TRUE(SliceAir(air, 1, 1.0e4, AirQuantity::Speed).points.empty());
    const auto lines = AirLines(air, 30);
    ASSERT_GT(lines.size(), 10U);
    double farthest = 0.0;
    for (const auto& line : lines) {
        ASSERT_EQ(line.points.size(), line.temperatures.size());
        ASSERT_EQ(line.points.size(), line.speeds.size());
        farthest = std::max(farthest, line.points.back().x - line.points.front().x);
    }
    EXPECT_GT(farthest, 150.0); // They follow the wind past the whole board.

    EXPECT_TRUE(std::ranges::any_of(found.value.warnings, [](const auto& w) { return w.find("U1") != std::string::npos; }));
    const auto report = WriteReport(found.value, {});
    EXPECT_NE(report.find("Temperature of the parts"), std::string::npos);
    EXPECT_NE(report.find("U1"), std::string::npos);
    EXPECT_EQ(report.find("CalculiX"), std::string::npos);
}

TEST(CoolingStudyTest, SaysWhatIsWrong) {
    auto r = BoardWithChip();
    r.study.loads.clear();
    EXPECT_NE(MissingInput(r.study).find("Heat Source"), std::string::npos);
    r = BoardWithChip();
    r.study.others[0].material.conductivityWmK = 0.0;
    EXPECT_NE(MissingInput(r.study).find("conductivity"), std::string::npos);
    r = BoardInCase(5.0);
    r.study.loads.back().at = {50.0, 40.0, 0.8}; // In the board
    r.study.loads.back().direction = {0.0, 0.0, 1.0};
    r.study.loads.back().diameter = 5.0;
    const auto inside = RunStudy(r);
    EXPECT_FALSE(inside);
    EXPECT_NE(inside.error.find("Fan 1"), std::string::npos) << inside.error;
    std::atomic<bool> cancel = true;
    r = BoardWithChip();
    r.cancel = &cancel;
    const auto cancelled = RunStudy(r);
    EXPECT_FALSE(cancelled);
    EXPECT_TRUE(cancelled.error.empty());
}

TEST(CoolingStudyTest, ABoxIsFoundByItsNumber) {
    AirField air;
    EXPECT_EQ(air.PlaceOf(0)[0], 0u); // Without any box
    EXPECT_TRUE(AirLines(air, 5).empty());
    EXPECT_TRUE(SliceAir(air, 2, 0.0, AirQuantity::Speed).points.empty());
    air.lines = {std::vector<double>{0, 1, 2, 3}, {0, 1, 2}, {0, 1, 2, 3, 4}};
    for (std::size_t cell = 0; cell < air.Cells(); ++cell) {
        const auto place = air.PlaceOf(cell);
        EXPECT_LT(place[0], 3u);
        EXPECT_LT(place[1], 2u);
        EXPECT_EQ(air.At(place[0], place[1], place[2]), cell);
    }
}

TEST(CoolingStudyTest, CellsBeyondCountingAreRefused) {
    for (const double size : {1.0e-5, 1.0e-8, 1.0e-300}) {
        auto r = BoardWithChip();
        r.study.elementSize = size;
        const auto out = RunStudy(r);
        ASSERT_FALSE(out) << size;
        EXPECT_NE(out.error.find("too small"), std::string::npos) << out.error;
    }
    for (const double away : {1.0e9, 1.0e300}) {
        auto r = BoardWithChip();
        r.study.elementSize = 0.0;
        Load fan = Wind(10.0);
        fan.kind = LoadKind::Fan;
        fan.at = {away, 40.0, 20.0};
        fan.diameter = 30.0;
        r.study.loads.push_back(fan);
        EXPECT_FALSE(RunStudy(r)) << away;
    }
}

TEST(CoolingStudyTest, IsSavedAndRead) {
    StudyBook book;
    book.studies.push_back(BoardInCase(5.0).study);
    book.studies[0].id = 1;
    book.active = 1;
    book.nextId = 4;
    book.studies[0].air = {40.0, {0.0, 1.0, 0.0}, 0.5, 70.0};
    const auto read = Parse(Serialize(book));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(Serialize(read.value), Serialize(book)); // Says what differs
    EXPECT_EQ(read.value, book);
}

} // namespace
