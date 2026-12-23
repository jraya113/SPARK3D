// Lattices inside of closed meshes.
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshedit/lattice.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <string>

namespace {

using namespace spark3d::meshedit;

double VolumeOf(const Triangles& mesh, double fromZ = -1.0e9, double toZ = 1.0e9) {
    // Parts of the body between two heights are cut out first.
    Triangles part = mesh;
    if (toZ < 1.0e8) {
        part = CutMesh(part, {{0, 0, toZ}, {0, 0, 1}, {1, 0, 0}}, true).value;
    }
    if (fromZ > -1.0e8) {
        part = CutMesh(part, {{0, 0, fromZ}, {0, 0, -1}, {1, 0, 0}}, true).value;
    }
    double sum = 0.0;
    for (const auto& c : part.corners) {
        const auto &a = part.points[c[0]], &b = part.points[c[1]], &d = part.points[c[2]];
        sum += (a.x * (b.y * d.z - b.z * d.y) + a.y * (b.z * d.x - b.x * d.z) + a.z * (b.x * d.y - b.y * d.x)) / 6.0;
    }
    return sum;
}

Triangles Cube(double side) {
    Triangles mesh;
    for (int i = 0; i < 8; ++i) {
        mesh.points.push_back({(i & 1) != 0 ? side : 0.0, (i & 2) != 0 ? side : 0.0, (i & 4) != 0 ? side : 0.0});
    }
    mesh.corners = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4}, {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
    return mesh;
}

class LatticeTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (!HasMeshBooleans()) {
            GTEST_SKIP() << "Built without Manifold";
        }
    }
};

TEST_F(LatticeTest, EveryCellTakesTheShareThatWasAskedFor) {
    for (int cell = 0; cell < kLatticeCells; ++cell) {
        SCOPED_TRACE(cell);
        Lattice s;
        s.size = {8.0, 8.0, 8.0};
        s.cell = static_cast<LatticeCell>(cell);
        for (const double share : {0.15, 0.4}) {
            s.solidity = share;
            const auto made = FillWithLattice(Cube(16.0), s);
            ASSERT_TRUE(made) << made.error;
            EXPECT_TRUE(CheckMesh(made.value).Closed());
            // Honeycombs do not repeat evenly in the cube, and sharp corners get a little rounder.
            EXPECT_NEAR(VolumeOf(made.value) / 4096.0, share, s.cell >= LatticeCell::DiamondWall ? 0.04 : 0.02);
        }
    }
}

TEST_F(LatticeTest, CellsCanBeLongTurnedAndMoved) {
    Lattice s;
    s.cell = LatticeCell::Octet;
    s.size = {10.0, 6.0, 15.0};
    s.turnDeg = {30.0, 0.0, 45.0};
    s.shift = {1.0, 2.0, 3.0};
    s.solidity = 0.25;
    const auto made = FillWithLattice(Cube(30.0), s);
    ASSERT_TRUE(made) << made.error;
    EXPECT_NEAR(VolumeOf(made.value) / 27000.0, 0.25, 0.03);
}

TEST_F(LatticeTest, MaterialGrowsAlongADirection) {
    Lattice s;
    s.spread = LatticeSpread::Along;
    s.solidity = 0.15;
    s.endSolidity = 0.55;
    const auto made = FillWithLattice(Cube(30.0), s);
    ASSERT_TRUE(made) << made.error;
    EXPECT_NEAR(VolumeOf(made.value, -1.0e9, 10.0) / 9000.0, 0.15 + 0.4 / 6.0, 0.03);
    EXPECT_NEAR(VolumeOf(made.value, 20.0, 1.0e9) / 9000.0, 0.55 - 0.4 / 6.0, 0.03);
}

TEST_F(LatticeTest, MaterialGathersAtChosenFaces) {
    Lattice s;
    s.spread = LatticeSpread::NearFaces;
    s.solidity = 0.15;
    s.endSolidity = 0.7;
    s.blend = 10.0;
    LatticeFaces faces;
    faces.nearby = Cube(30.0);
    faces.nearby.corners = {{0, 2, 1}, {1, 2, 3}}; // The bottom
    const auto made = FillWithLattice(Cube(30.0), s, faces);
    ASSERT_TRUE(made) << made.error;
    EXPECT_NEAR(VolumeOf(made.value, 10.0, 1.0e9) / 18000.0, 0.15, 0.02);
    EXPECT_NEAR(VolumeOf(made.value, -1.0e9, 10.0) / 9000.0, 0.425, 0.04);
}

TEST_F(LatticeTest, ASkinClosesTheOutside) {
    Lattice s;
    s.solidity = 0.2;
    s.skin = 1.5;
    const double skin = 27000.0 - std::pow(27.0, 3);
    const auto made = FillWithLattice(Cube(30.0), s);
    ASSERT_TRUE(made) << made.error;
    EXPECT_TRUE(CheckMesh(made.value).Closed());
    EXPECT_NEAR(VolumeOf(made.value), skin + 0.2 * std::pow(27.0, 3), 500.0);

    LatticeFaces faces; // Open at the top
    faces.covered = Cube(30.0);
    std::erase_if(faces.covered.corners, [](const auto& c) { return c[0] >= 4 && c[1] >= 4 && c[2] >= 4; });
    ASSERT_EQ(faces.covered.corners.size(), 10u);
    const auto open = FillWithLattice(Cube(30.0), s, faces);
    ASSERT_TRUE(open) << open.error;
    EXPECT_NEAR(VolumeOf(made.value) - VolumeOf(open.value), 0.8 * 1.5 * 27.0 * 27.0, 120.0);
}

TEST_F(LatticeTest, SaysHowThickTheWallsAre) {
    Lattice s;
    s.cell = LatticeCell::Cross; // Three rods of radius r: about 3 pi r^2 L - 8 sqrt(2) r^3
    const double r = 0.5 * ThicknessOf(s, 0.2);
    EXPECT_NEAR((3.0 * 3.14159 * r * r * 10.0 - 8.0 * std::sqrt(2.0) * r * r * r) / 1000.0, 0.2, 0.01);
    s.cell = LatticeCell::Gyroid; // A wall of 3.09 L^2 in each cell
    EXPECT_NEAR(ThicknessOf(s, 0.2) * 3.09 * 100.0 / 1000.0, 0.2, 0.03);
    s.cell = LatticeCell::SchwarzP; // 2.35 L^2
    EXPECT_NEAR(ThicknessOf(s, 0.2) * 2.35 * 100.0 / 1000.0, 0.2, 0.03);
    s.cell = LatticeCell::SchwarzD; // 3.84 L^2
    EXPECT_NEAR(ThicknessOf(s, 0.2) * 3.84 * 100.0 / 1000.0, 0.2, 0.03);
    s.cell = LatticeCell::Honeycomb;
    EXPECT_NEAR(ThicknessOf(s, 0.19), 1.0, 0.05); // 1 - 0.9^2
}

TEST_F(LatticeTest, RefusesWhatCannotWork) {
    Lattice s;
    s.solidity = 0.0;
    EXPECT_FALSE(FillWithLattice(Cube(30.0), s));
    s.solidity = 0.3;
    s.size = {0.2, 0.2, 0.2};
    EXPECT_NE(FillWithLattice(Cube(30.0), s).error.find("too small"), std::string::npos);
    s.size = {10.0, 10.0, 0.0};
    EXPECT_FALSE(FillWithLattice(Cube(30.0), s));
    auto open = Cube(30.0);
    open.corners.pop_back();
    s.size = {10.0, 10.0, 10.0};
    EXPECT_FALSE(FillWithLattice(open, s));
}

TEST_F(LatticeTest, StaysAClosedMeshForOtherCommands) {
    const auto cube = Cube(20.0);
    for (int cell = 0; cell < kLatticeCells; ++cell) {
        Lattice lattice;
        lattice.cell = static_cast<LatticeCell>(cell);
        lattice.detail = 0.3;
        lattice.skin = 1.0;
        const auto made = FillWithLattice(cube, lattice);
        ASSERT_TRUE(made) << cell << ": " << made.error;
        const auto check = CheckMesh(spark3d::kernel::JoinCorners(made.value));
        EXPECT_TRUE(check.Closed()) << cell << " has " << check.badEdges << " bad edges and " << check.openings << " openings";
    }
}

TEST_F(LatticeTest, NumbersBeyondAllMeasureAreRefused) {
    for (const double huge : {1.0e200, 1.0e308, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        SCOPED_TRACE(huge);
        for (int cell = 0; cell < kLatticeCells; ++cell) {
            Lattice s;
            s.cell = static_cast<LatticeCell>(cell);
            s.size = {huge, huge, 10.0};
            EXPECT_FALSE(FillWithLattice(Cube(20.0), s));
        }
        Lattice moved;
        moved.shift.x = huge;
        EXPECT_FALSE(FillWithLattice(Cube(20.0), moved));
        Lattice turned;
        turned.turnDeg.z = huge;
        EXPECT_FALSE(FillWithLattice(Cube(20.0), turned));
    }
    Lattice tiny;
    tiny.size = {1.0e-200, 1.0e-200, 1.0e-200};
    EXPECT_FALSE(FillWithLattice(Cube(20.0), tiny));
}

} // namespace
