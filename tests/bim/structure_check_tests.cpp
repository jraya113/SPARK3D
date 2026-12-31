#include "sample_house.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/structure_check.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numeric>

using namespace spark3d::bim;

namespace {

constexpr const char* kSteel = "Steel S235";

/// Four columns of 200 mm, 6 by 5 m apart, with beams of 200 by 300 mm on all sides, below level 2 at 3 m
IfcDocument Table() {
    auto building = EmptyBuilding("Table", 2, 3.0);
    const std::vector<Vec3> corners{{0, 0, 0}, {6, 0, 0}, {6, 5, 0}, {0, 5, 0}};
    for (std::size_t i = 0; i < 4; ++i) {
        const std::string number = std::to_string(i + 1);
        EXPECT_TRUE(BimAuthoring::AddStructuralColumn(building, "C" + number, "Column " + number, "LVL_1", "LVL_2", corners[i].x, corners[i].y, 0.2, kSteel));
        EXPECT_TRUE(BimAuthoring::AddStructuralBeam(building, "B" + number, "Beam " + number, "LVL_2", corners[i], corners[(i + 1) % 4], 0.2, 0.3, 0.2, kSteel));
    }
    UpdateShapes(building);
    return building;
}

MemberCheck Of(const StructureCheck& check, const std::string& id) {
    return *std::find_if(check.members.begin(), check.members.end(), [&](const auto& each) { return each.id == id; });
}

double Down(const StructureCheck& check) {
    return std::accumulate(check.supports.begin(), check.supports.end(), 0.0, [](double sum, const auto& each) { return sum + each.downKn; });
}

} // namespace

TEST(StructureCheck, FourColumnsCarryTheFloorAndTheWeight) {
    auto building = Table();
    // The floor lies on the beams, whose top is 200 mm below the level.
    ASSERT_TRUE(BimAuthoring::AddSlab(building, "FLOOR", "Floor", "LVL_2", 0, 0, 6, 5, 0.2, "Concrete"));
    UpdateShapes(building);
    ASSERT_NEAR(building.FindElement("FLOOR")->bounds.min.z, 2.8, 1e-9);
    StructureLoads loads;
    loads.floorKpa = 3.0;
    const auto got = CheckStructure(building, loads);
    ASSERT_TRUE(got) << got.error;
    EXPECT_EQ(got.value.members.size(), 8U);
    EXPECT_EQ(got.value.supports.size(), 4U);
    EXPECT_NEAR(got.value.floorKn, 90.0, 1e-6);
    const double floor = PartAmounts(building).MassOf(*building.FindElement("FLOOR")) * 9.81e-3;
    EXPECT_GT(got.value.weightKn, floor);
    EXPECT_NEAR(Down(got.value), 1.35 * got.value.weightKn + 1.5 * 90.0, 0.01);
    for (const auto& support : got.value.supports) {
        EXPECT_NEAR(support.downKn, Down(got.value) / 4.0, 1.5);
        EXPECT_LT(support.upKn, 1e-6);
        EXPECT_EQ(support.part.front(), 'C');
    }
    // The long beams get a trapezoid and the short ones a triangle of the floor.
    EXPECT_GT(Of(got.value, "B1").momentKnm, Of(got.value, "B2").momentKnm);
    EXPECT_NEAR(Of(got.value, "B1").momentKnm, Of(got.value, "B3").momentKnm, 1.5);
}

TEST(StructureCheck, AHingedBeamHasTheMomentOfTheTextbook) {
    auto building = Table();
    StructureLoads loads;
    loads.floorKpa = 0.0;
    loads.beamsAreHinged = true;
    EXPECT_FALSE(CheckStructure(building, loads)); // Hinges everywhere fall over.
    loads.feetAreFixed = true;
    const auto got = CheckStructure(building, loads);
    ASSERT_TRUE(got) << got.error;
    const double q = 0.2 * 0.3 * FactorsOf(kSteel).densityKgM3 * 9.81e-3;
    const auto beam = Of(got.value, "B1");
    EXPECT_NEAR(beam.momentKnm, 1.35 * q * 36.0 / 8.0, 0.01);
    EXPECT_NEAR(beam.sagMm, 5.0 * q * 1296.0 / 384.0 / (210e6 * 0.2 * 0.027 / 12.0) * 1000.0, 0.05);
    EXPECT_NEAR(beam.mostSagMm, 20.0, 1e-6);
    EXPECT_NEAR(*beam.use, beam.momentKnm / 1000.0 / (0.2 * 0.09 / 6.0) / 235.0, 1e-3);
    EXPECT_TRUE(beam.IsRight());
}

TEST(StructureCheck, WindLeansTheColumnsAndIsHeldAtTheGround) {
    const auto building = Table();
    StructureLoads loads;
    loads.floorKpa = 0.0;
    loads.windKn = 40.0;
    const auto got = CheckStructure(building, loads);
    ASSERT_TRUE(got) << got.error;
    double side = 0.0;
    for (const auto& support : got.value.supports) {
        side += support.sideKn;
    }
    EXPECT_GT(side, 1.5 * 40.0); // The weight pushes the feet, too.
    EXPECT_LT(side, 1.5 * 40.0 + 20.0);
    EXPECT_GT(Of(got.value, "C1").sagMm, 0.5);
    EXPECT_NEAR(Of(got.value, "C1").mostSagMm, 10.0, 1e-6);
    loads.rules = LoadRules::American;
    const auto american = CheckStructure(building, loads);
    ASSERT_TRUE(american);
    EXPECT_LT(Of(american.value, "C1").sideMomentKnm, Of(got.value, "C1").sideMomentKnm);
}

TEST(StructureCheck, FindsWhereBeamsMeet) {
    auto building = Table();
    // A beam that ends at the sides of two others, and one that lies on a wall
    ASSERT_TRUE(BimAuthoring::AddStructuralBeam(building, "JOIST", "Joist", "LVL_2", {3, 0.1, 0}, {3, 4.9, 0}, 0.1, 0.2, 0.2, "Timber C24"));
    ASSERT_TRUE(BimAuthoring::AddWallBetween(building, "WALL", "Wall", "LVL_1", {12, 0, 0}, {12, 5, 0}, 0.3, 2.5, "Brick"));
    ASSERT_TRUE(BimAuthoring::AddStructuralBeam(building, "LAID", "Laid", "LVL_2", {6.1, 5, 0}, {12, 5, 0}, 0.1, 0.3, 0.2, kSteel));
    UpdateShapes(building);
    const auto got = CheckStructure(building, {});
    ASSERT_TRUE(got) << got.error;
    EXPECT_EQ(got.value.supports.size(), 5U);
    EXPECT_EQ(got.value.members.size(), 10U);
    EXPECT_NEAR(Of(got.value, "JOIST").lengthM, 4.8, 1e-9);
    EXPECT_TRUE(Of(got.value, "JOIST").use);
    // A beam in the air
    ASSERT_TRUE(BimAuthoring::AddStructuralBeam(building, "LOOSE", "Loose", "LVL_2", {20, 0, 0}, {25, 0, 0}, 0.1, 0.3, 0.2, kSteel));
    const auto loose = CheckStructure(building, {});
    EXPECT_FALSE(loose);
    EXPECT_NE(loose.error.find("move freely"), std::string::npos);
    EXPECT_FALSE(CheckStructure(SampleHouse(), {}));
}

TEST(StructureCheck, KnowsTheStrengthOfMaterials) {
    EXPECT_NEAR(*StrengthOf("Steel S355"), 355.0, 1e-9);
    EXPECT_NEAR(*StrengthOf("Steel"), 235.0, 1e-9);
    EXPECT_NEAR(*StrengthOf("Steel ASTM A992"), 345.0, 1e-9);
    EXPECT_NEAR(*StrengthOf("Timber C24"), 24.0 * 0.8 / 1.3, 1e-9);
    EXPECT_NEAR(*StrengthOf("Glulam GL 28h"), 28.0 * 0.8 / 1.25, 1e-9);
    EXPECT_FALSE(StrengthOf("Concrete C30/37"));
}

TEST(StructureCheck, AShortEndBeyondAColumnIsNoSpan) {
    const auto girder = [](double beyond) {
        auto building = EmptyBuilding("Portal", 2, 3.0);
        for (const double x : {0.0, 5.5}) {
            EXPECT_TRUE(BimAuthoring::AddStructuralColumn(building, x > 0.0 ? "C2" : "C1", "Column", "LVL_1", "LVL_2", x, 0, 0.1, kSteel));
        }
        EXPECT_TRUE(BimAuthoring::AddStructuralBeam(building, "B", "Girder", "LVL_2", {-beyond, 0, 0}, {5.5 + beyond, 0, 0}, 0.3, 0.3, 0.2, kSteel));
        UpdateShapes(building);
        StructureLoads loads;
        loads.feetAreFixed = true;
        const auto got = CheckStructure(building, loads);
        EXPECT_TRUE(got) << got.error;
        return Of(got.value, "B");
    };
    EXPECT_NEAR(girder(0.15).mostSagMm, 5500.0 / 300.0, 0.01);
    EXPECT_NEAR(girder(1.5).lengthM, 8.5, 1e-6);
}
