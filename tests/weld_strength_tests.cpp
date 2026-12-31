// The strength of welds in studies, compared with examples worked out by hand.
#include "spark3d/simulation/fatigue.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "spark3d/simulation/weld_check.hpp"
#include "weld_test_shapes.hpp"

#include <gtest/gtest.h>

#include <cmath>

namespace {

using namespace spark3d;
using namespace spark3d::simulation;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Vec3;
using weld_tests::Box;
using weld_tests::Face;

Material Steel(double breaks, double yields) {
    Material m;
    m.name = "Steel";
    m.youngMPa = 210000.0;
    m.densityKgM3 = 7850.0;
    m.breakMPa = breaks;
    m.yieldMPa = yields;
    return m;
}

class WeldStrengthTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (!SolverIsInstalled()) {
            GTEST_SKIP() << "CalculiX is not installed";
        }
        request.study.id = 1;
        request.study.name = "Study";
        request.study.material = Steel(360.0, 235.0);
    }
    void Add(const std::string& id, const Shape& shape) {
        if (request.study.bodyId.empty()) {
            request.study.bodyId = id;
            request.shape = shape;
        } else {
            request.study.others.push_back({id, request.study.material});
            request.others.push_back(shape);
        }
        for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
            request.faceIndices[FaceKey(request.study, id, std::to_string(face.index))] = face.index;
        }
    }
    void AddWeld(const std::string& id, const kernel::Result<kernel::WeldBead>& bead, const std::string& first, const std::string& second) {
        ASSERT_TRUE(bead) << bead.error;
        Add(id, bead.value.shape);
        request.welds.push_back({id, {first, second}, bead.value.sections});
    }
    std::string FaceTowards(const std::string& id, const Shape& shape, Vec3 way) { return FaceKey(request.study, id, std::to_string(Face(shape, way).faces.front())); }
    void Fix(const std::string& face) {
        Support s;
        s.id = 10;
        s.faceIds = {face};
        request.study.supports.push_back(s);
    }
    void Push(const std::string& face, Vec3 force) {
        Load load;
        load.id = 20 + static_cast<int>(request.study.loads.size());
        load.faceIds = {face};
        load.magnitude = std::sqrt(force.x * force.x + force.y * force.y + force.z * force.z);
        load.along = LoadDirection::Vector;
        load.direction = force;
        request.study.loads.push_back(load);
    }
    StudyResult Solve() {
        auto result = RunStudy(request);
        EXPECT_TRUE(result) << result.error;
        return result.value;
    }

    RunRequest request;
};

kernel::FilletBead Throat(double a) {
    kernel::FilletBead bead;
    bead.firstLeg = a;
    bead.isThroat = true;
    return bead;
}

TEST_F(WeldStrengthTest, PlatesThatOverlap) {
    // Two welds with a throat of 5 mm and a length of 370 mm carry 720 kN along them.
    request.study.material = Steel(340.0, 235.0);
    const Shape top = Box({0, 0, 12}, {600, 240, 15});
    const Shape below = Box({230, -30, 0}, {600, 300, 12});
    Add("top", top);
    Add("below", below);
    AddWeld("one", MakeFilletBead(Face(top, {0, -1, 0}), Face(below, {0, 0, 1}), Throat(5.0)), "top", "below");
    AddWeld("two", MakeFilletBead(Face(top, {0, 1, 0}), Face(below, {0, 0, 1}), Throat(5.0)), "top", "below");
    Fix(FaceTowards("below", below, {1, 0, 0}));
    Push(FaceTowards("top", top, {-1, 0, 0}), {-720000, 0, 0});
    const auto result = Solve();
    ASSERT_EQ(result.welds.size(), 2u);
    for (const auto& weld : result.welds) {
        EXPECT_NEAR(weld.force.x, -360000.0, 3600.0);
        EXPECT_NEAR(weld.length, 370.0, 0.1);
        EXPECT_NEAR(weld.allowed, 340.0, 1.0e-6);
        EXPECT_NEAR(weld.use, 0.99, 0.05);
    }
}

TEST_F(WeldStrengthTest, APlateThatStandsOutFromAColumn) {
    // 20 x 500 mm, 1.2 m long, with 150 kN down and 100 kN out at its end, and a throat of 10 mm on both sides.
    request.study.material = Steel(510.0, 355.0);
    const Shape column = Box({-60, -150, -350}, {60, 300, 700});
    const Shape plate = Box({0, -10, -250}, {1200, 20, 500});
    Add("plate", plate);
    Add("column", column);
    AddWeld("one", MakeFilletBead(Face(plate, {0, -1, 0}), Face(column, {1, 0, 0}), Throat(10.0)), "plate", "column");
    AddWeld("two", MakeFilletBead(Face(plate, {0, 1, 0}), Face(column, {1, 0, 0}), Throat(10.0)), "plate", "column");
    Fix(FaceTowards("column", column, {-1, 0, 0}));
    Push(FaceTowards("plate", plate, {1, 0, 0}), {100000, 0, -150000});
    const auto result = Solve();
    ASSERT_EQ(result.welds.size(), 2u);
    // 1000 N/mm from bending and 100 N/mm from the pull across the weld, at 45 degrees to its throat
    const double across = (180.0e6 / (2.0 * 500.0 * 500.0 / 6.0) + 100000.0 / 1000.0) / 10.0;
    const double along = 150000.0 / 10000.0;
    const double stress = std::sqrt(2.0 * across * across + 3.0 * along * along);
    for (const auto& weld : result.welds) {
        EXPECT_NEAR(weld.stress, stress, 0.05 * stress);
        EXPECT_NEAR(weld.allowed, 510.0 / (0.9 * 1.25), 1.0e-6);
        EXPECT_NEAR(std::abs(weld.at.z), 250.0, 15.0);
    }
}

TEST_F(WeldStrengthTest, AWallThatIsPulledOffItsPlate) {
    // With AISC 360: 0.75 x 0.6 x 482 MPa on the throat, and half more across the weld.
    const Shape plate = Box({-100, -100, -20}, {200, 200, 20});
    const Shape wall = Box({-50, -5, 0}, {100, 10, 80});
    Add("plate", plate);
    Add("wall", wall);
    auto bead = Throat(4.0);
    bead.bothSides = true;
    AddWeld("weld", MakeFilletBead(Face(wall, {0, -1, 0}), Face(plate, {0, 0, 1}), bead), "wall", "plate");
    Fix(FaceTowards("plate", plate, {0, 0, -1}));
    Push(FaceTowards("wall", wall, {0, 0, 1}), {0, 0, 80000});
    request.study.welds.code = WeldCode::Aisc;
    auto result = Solve();
    ASSERT_EQ(result.welds.size(), 1u);
    EXPECT_NEAR(result.welds[0].stress, 100.0, 5.0);
    EXPECT_NEAR(result.welds[0].allowed, 216.9, 0.1);
    request.study.welds.strongerAcross = true;
    result = Solve();
    EXPECT_NEAR(result.welds[0].allowed, 1.5 * 216.9, 5.0);
}

TEST_F(WeldStrengthTest, AGrooveThroughThePlateIsAsStrongAsThePlate) {
    const Shape left = Box({0, 0, 0}, {100, 60, 10});
    const Shape right = Box({100, 0, 0}, {100, 60, 10});
    kernel::GrooveBead groove;
    const auto made = MakeGrooveBead(Face(left, {0, 0, 1}), Face(right, {0, 0, 1}), groove);
    ASSERT_TRUE(made) << made.error;
    Add("left", made.value.first);
    Add("right", made.value.second);
    AddWeld("weld", kernel::Result<kernel::WeldBead>::Success(made.value.bead), "left", "right");
    Fix(FaceTowards("left", made.value.first, {-1, 0, 0}));
    Push(FaceTowards("right", made.value.second, {1, 0, 0}), {60000, 0, 0});
    const auto result = Solve();
    ASSERT_EQ(result.welds.size(), 1u);
    EXPECT_TRUE(result.welds[0].isWhole);
    EXPECT_NEAR(result.welds[0].stress, 100.0, 5.0);
    EXPECT_NEAR(result.welds[0].use, 100.0 / 235.0, 0.03);
}

TEST_F(WeldStrengthTest, ARibAcrossAPlateHardlyRaisesTheStressBesideIt) {
    // The hot-spot stress beside ribs on both sides of a plate under tension is the stress of the plate.
    const Shape plate = Box({-100, 0, -5}, {200, 40, 10});
    const Shape upper = Box({-4, 0, 5}, {8, 40, 30});
    const Shape lower = Box({-4, 0, -35}, {8, 40, 30});
    auto bead = Throat(4.0);
    bead.bothSides = true;
    Add("plate", plate);
    Add("upper", upper);
    Add("lower", lower);
    AddWeld("one", MakeFilletBead(Face(upper, {-1, 0, 0}), Face(plate, {0, 0, 1}), bead), "upper", "plate");
    AddWeld("two", MakeFilletBead(Face(lower, {-1, 0, 0}), Face(plate, {0, 0, -1}), bead), "lower", "plate");
    Fix(FaceTowards("plate", plate, {-1, 0, 0}));
    Push(FaceTowards("plate", plate, {1, 0, 0}), {40000, 0, 0}); // 100 MPa
    request.study.kind = StudyKind::Fatigue;
    const auto result = Solve();
    ASSERT_TRUE(result.fatigue);
    ASSERT_EQ(result.fatigue->welds.size(), 2u);
    for (const auto& weld : result.fatigue->welds) {
        EXPECT_TRUE(weld.isKnown);
        EXPECT_FALSE(weld.isAtRoot);
        EXPECT_EQ(weld.partId, "plate");
        // Very small elements give 104 MPa. These are larger, and may only err to the safe side.
        EXPECT_GE(weld.stress, 100.0);
        EXPECT_LE(weld.stress, 1.1 * 104.0);
        // Class 90 of the International Institute of Welding
        EXPECT_NEAR(weld.cycles, 2.0e6 * std::pow(90.0 / weld.stress, 3.0), 2.0e4);
    }
    EXPECT_GE(result.fatigue->weld, 0);
    EXPECT_LT(result.mesh.elements.size(), 80000u);
}

TEST_F(WeldStrengthTest, AThinWeldThatIsPulledBreaksFromItsRoot) {
    const Shape plate = Box({-100, -50, -20}, {200, 100, 20});
    const Shape wall = Box({-50, -10, 0}, {100, 20, 60});
    Add("plate", plate);
    Add("wall", wall);
    auto bead = Throat(4.0);
    bead.bothSides = true;
    AddWeld("weld", MakeFilletBead(Face(wall, {0, -1, 0}), Face(plate, {0, 0, 1}), bead), "wall", "plate");
    Fix(FaceTowards("plate", plate, {0, 0, -1}));
    Push(FaceTowards("wall", wall, {0, 0, 1}), {0, 0, 80000}); // 100 MPa in the throats
    request.study.kind = StudyKind::Fatigue;
    const auto result = Solve();
    ASSERT_TRUE(result.fatigue);
    ASSERT_EQ(result.fatigue->welds.size(), 1u);
    const auto& weld = result.fatigue->welds.front();
    EXPECT_TRUE(weld.isAtRoot);
    EXPECT_NEAR(weld.stress, 100.0, 5.0);
    EXPECT_NEAR(weld.cycles, 2.0e6 * std::pow(36.0 / weld.stress, 3.0), 2.0e3);
    EXPECT_EQ(result.fatigue->weld, 0);
    EXPECT_NEAR(result.fatigue->shortest, weld.cycles, 1.0);
}

TEST(WeldCheckTest, ReadsTheStrengthOfAFillerFromItsName) {
    EXPECT_EQ(FillerStrength("E7018"), 482.0);
    EXPECT_EQ(FillerStrength("ER70S-6"), 482.0);
    EXPECT_EQ(FillerStrength("AWS E8018-C1"), 551.0);
    EXPECT_EQ(FillerStrength("E11018-M"), 758.0);
    EXPECT_EQ(FillerStrength("E70"), 482.0);
    for (const char* other : {"", "E 42 4 B", "G 42 4 M21 3Si1", "ER308L", "ER4043", "WELD"}) {
        EXPECT_EQ(FillerStrength(other), std::nullopt) << other;
    }
}

} // namespace
