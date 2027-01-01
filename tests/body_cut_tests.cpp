#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/body_cut.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <map>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using kernel::BooleanOp;
using kernel::CutPassages;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Vec3;
constexpr double kPi = std::numbers::pi;

Shape Plate() { return KernelAdapter::MakeBox(40, 40, 5, {-20, -20, 0}).value; }
/// Upright through the plate
Shape Rod(double radius, double x = 0.0) { return KernelAdapter::MakeCylinder(radius, 50, {{x, 0, -20}, {0, 0, 1}}).value; }
Shape Tube(double outer, double inner, double x = 0.0) { return KernelAdapter::Boolean(Rod(outer, x), Rod(inner, x), BooleanOp::Cut).value; }
double Volume(const Shape& shape) { return KernelAdapter::ComputeVolume(shape).value; }

TEST(BodyCutTest, ARodLeavesItsHole) {
    const auto cut = CutPassages(Plate(), {Rod(6)});
    ASSERT_TRUE(cut) << cut.error;
    ASSERT_TRUE(cut.value.met);
    EXPECT_NEAR(Volume(cut.value.shape), 8000.0 - kPi * 36 * 5, 1e-3);
    EXPECT_EQ(cut.value.history.faces.size(), 6U);
}

TEST(BodyCutTest, ATubeLeavesAnOpenHole) {
    const auto cut = CutPassages(Plate(), {Tube(6, 5)});
    ASSERT_TRUE(cut) << cut.error;
    EXPECT_NEAR(Volume(cut.value.shape), 8000.0 - kPi * 36 * 5, 1e-3) << "no plug stays inside the tube";
    EXPECT_EQ(kernel::SolidsIn(cut.value.shape).size(), 1U);
}

TEST(BodyCutTest, ASquareTubeLeavesAnOpenHole) {
    const auto tube = KernelAdapter::Boolean(KernelAdapter::MakeBox(10, 10, 50, {-5, -5, -20}).value,
                                             KernelAdapter::MakeBox(8, 8, 50, {-4, -4, -20}).value, BooleanOp::Cut);
    const auto cut = CutPassages(Plate(), {tube.value}, 0.2);
    ASSERT_TRUE(cut) << cut.error;
    EXPECT_NEAR(Volume(cut.value.shape), 8000.0 - 10.4 * 10.4 * 5, 1e-3);
}

TEST(BodyCutTest, ATubeInATubeLeavesOneHole) {
    const auto cut = CutPassages(Plate(), {Tube(10, 9), Tube(6, 5)});
    ASSERT_TRUE(cut) << cut.error;
    EXPECT_NEAR(Volume(cut.value.shape), 8000.0 - kPi * 100 * 5, 1e-3);
}

TEST(BodyCutTest, ClearanceMakesTheHolesWider) {
    const auto cut = CutPassages(Plate(), {Rod(3, -10), Tube(4, 3, 10)}, 0.5);
    ASSERT_TRUE(cut) << cut.error;
    EXPECT_NEAR(Volume(cut.value.shape), 8000.0 - kPi * (3.5 * 3.5 + 4.5 * 4.5) * 5, 1e-2);
    EXPECT_FALSE(CutPassages(Plate(), {Rod(3)}, -1.0));
}

TEST(BodyCutTest, PiecesBesideARodStay) {
    // The rod is wider than the strip, so it parts it. Both ends belong to the body.
    const auto strip = KernelAdapter::MakeBox(60, 6, 5, {-20, -3, 0}).value;
    const auto cut = CutPassages(strip, {Rod(5)});
    ASSERT_TRUE(cut) << cut.error;
    EXPECT_EQ(kernel::SolidsIn(cut.value.shape).size(), 2U);
    // A tube as wide as that also has a piece inside. That one goes.
    const auto round = CutPassages(strip, {Tube(5, 4.5)});
    ASSERT_TRUE(round) << round.error;
    EXPECT_NEAR(Volume(round.value.shape), Volume(cut.value.shape), 1e-3);
}

TEST(BodyCutTest, APieceThatOnlyTouchesTheRodStays) {
    // The rod parts a small ring that is open at one side. Its center of mass lies in the rod.
    const auto ring = KernelAdapter::Boolean(Rod(8), Rod(5), BooleanOp::Cut).value;
    const auto open = KernelAdapter::Boolean(ring, KernelAdapter::MakeBox(4, 20, 60, {5, -10, -25}).value, BooleanOp::Cut).value;
    const auto both = KernelAdapter::Boolean(open, KernelAdapter::MakeBox(60, 60, 5, {-30, -30, 40}).value, BooleanOp::Fuse).value;
    const auto parted = KernelAdapter::MakeBox(60, 60, 4, {-30, -30, 24}).value;
    const auto cut = CutPassages(both, {KernelAdapter::Boolean(parted, Rod(6), BooleanOp::Fuse).value});
    ASSERT_TRUE(cut) << cut.error;
    EXPECT_GE(kernel::SolidsIn(cut.value.shape).size(), 2U) << "the open ring below is no plug";
}

TEST(BodyCutTest, SaysWhenNothingMeetsOrNothingIsLeft) {
    const auto beside = CutPassages(Plate(), {Rod(3, 100)});
    ASSERT_TRUE(beside) << beside.error;
    EXPECT_FALSE(beside.value.met);
    EXPECT_FALSE(CutPassages(Plate(), {KernelAdapter::MakeBox(60, 60, 60, {-30, -30, -30}).value}));
    EXPECT_FALSE(CutPassages(Plate(), {Shape()}));
}

class CutWithPartsTest : public ::testing::Test {
protected:
    std::string Add(document::FeatureType type, const Vec3& origin, const std::map<std::string, double>& parameters) {
        document::FeatureNode f;
        f.type = type;
        f.origin = origin;
        f.parameters = parameters;
        const auto done = session.AddFeature(f);
        EXPECT_TRUE(done.ok) << done.error;
        return session.ListBodies().back().id;
    }
    std::string Ring(double z) {
        return Add(document::FeatureType::Box, {-20, -20, z}, {{"dx", 40}, {"dy", 40}, {"dz", 5}});
    }
    document::DocumentSession session;
};

TEST_F(CutWithPartsTest, CutsSeveralPartsAndFollowsTheRod) {
    namespace param = document::param;
    const auto low = Ring(0), high = Ring(20), away = Ring(200);
    const auto rod = Add(document::FeatureType::Cylinder, {0, 0, -10}, {{"radius", 3}, {"height", 50}});
    document::FeatureNode cut;
    cut.type = document::FeatureType::CutParts;
    cut.targetBodyId = low;
    cut.toolBodyIds = {high, away, rod};
    EXPECT_FALSE(session.AddFeature(cut).ok) << "neither a sketch nor cutting parts";
    cut.parameters = {{param::kCuttingParts, 1}, {param::kClearance, 0.1}};
    const auto done = session.AddFeature(cut);
    ASSERT_TRUE(done.ok) << done.error;
    const double left = 8000.0 - kPi * 3.1 * 3.1 * 5;
    EXPECT_NEAR(session.GetBodyVolume(low).value, left, 1e-2);
    EXPECT_NEAR(session.GetBodyVolume(high).value, left, 1e-2);
    EXPECT_NEAR(session.GetBodyVolume(away).value, 8000.0, 1e-6);
    EXPECT_NEAR(session.GetBodyVolume(rod).value, kPi * 9 * 50, 1e-3) << "the rod stays as it is";

    // A thicker rod takes its hole along.
    for (auto f : session.ListFeatures()) {
        if (f.outputBodyId == rod) {
            f.parameters["radius"] = 4;
            ASSERT_TRUE(session.UpdateFeature(f).ok);
        }
    }
    EXPECT_NEAR(session.GetBodyVolume(low).value, 8000.0 - kPi * 4.1 * 4.1 * 5, 1e-2);
    EXPECT_TRUE(session.ValidateAll());

    document::DocumentSession again;
    ASSERT_TRUE(again.LoadState(session.ExportState()).ok);
    EXPECT_NEAR(again.GetBodyVolume(high).value, 8000.0 - kPi * 4.1 * 4.1 * 5, 1e-2);

    auto wrong = session.ListFeatures().back();
    wrong.toolBodyIds = {low, low};
    EXPECT_FALSE(session.UpdateFeature(wrong).ok);
}

} // namespace
