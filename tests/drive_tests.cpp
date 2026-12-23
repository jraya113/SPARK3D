// Belts, chains and their wheels.
#include "spark3d/generators/drives.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

namespace {

using namespace spark3d::generators;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;

double VolumeOf(const Shape& shape) { return KernelAdapter::ComputeVolume(shape).value; }
double Shared(const Shape& a, const Shape& b) {
    const auto common = KernelAdapter::Boolean(a, b, BooleanOp::Common);
    return common ? VolumeOf(common.value) : 0.0; // Fails when nothing is left
}
void ExpectGood(const spark3d::kernel::Result<Shape>& part, const std::string& what) {
    ASSERT_TRUE(part) << what << ": " << part.error;
    EXPECT_TRUE(KernelAdapter::Validate(part.value).isValid) << what;
}

} // namespace

TEST(DriveTest, AStandardVBeltFitsItsPulleys) {
    DriveSpec s;
    s.size = 1; // SPA
    s.diameter = 100;
    s.matingDiameter = 200;
    s.centerDistance = 300;
    const auto facts = DescribeDrive(s);
    ASSERT_TRUE(facts) << facts.error;
    EXPECT_NEAR(facts.value.length, 1120.0, 1e-6) << "the nearest one";
    EXPECT_NEAR(facts.value.ratio, 2.0, 1e-9);
    // The usual formula for the length of an open belt
    const double c = facts.value.centerDistance;
    EXPECT_NEAR(2 * c + std::numbers::pi / 2 * 300 + 100.0 * 100.0 / (4 * c), 1120.0, 0.5);
    s.strands = 2;
    const auto first = MakeDriveWheel(s, false, {20, 40, 10, true});
    const auto second = MakeDriveWheel(s, true);
    const auto belt = MakeBeltOrChain(s);
    ExpectGood(first, "pulley");
    ExpectGood(second, "second pulley");
    ExpectGood(belt, "belts");
    // Length on the datum line times the area of the trapezoid, twice
    EXPECT_NEAR(VolumeOf(belt.value), 2 * 1120.0 * 10.0 * 0.5 * (12.7 + 12.7 - 20.0 * std::tan(20.0 * std::numbers::pi / 180.0)), 3000.0);
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(first.value).value.max.x, 52.75, 0.05);
}

TEST(DriveTest, TeethOfTheBeltLieInTheGaps) {
    for (int size = 0; size < static_cast<int>(DriveSizes(DriveKind::TimingBelt).size()); ++size) {
        DriveSpec s;
        s.kind = DriveKind::TimingBelt;
        s.size = size;
        s.teeth = 16;
        s.matingTeeth = 30;
        s.centerDistance = 20.0 * (size == 0 ? 2.5 : size == 1 ? 5.0 : size == 2 ? 10.0 : 20.0);
        const std::string name = DriveSizes(DriveKind::TimingBelt)[static_cast<std::size_t>(size)];
        const auto first = MakeDriveWheel(s, false);
        const auto second = MakeDriveWheel(s, true);
        const auto belt = MakeBeltOrChain(s);
        ExpectGood(first, name);
        ExpectGood(second, name);
        ExpectGood(belt, name);
        EXPECT_LT(Shared(first.value, belt.value), 0.002 * VolumeOf(belt.value)) << name;
        EXPECT_LT(Shared(second.value, belt.value), 0.002 * VolumeOf(belt.value)) << name;
    }
}

TEST(DriveTest, RollersLieInTheGapsOfTheSprockets) {
    for (int size : {1, 4, 7}) {
        DriveSpec s;
        s.kind = DriveKind::Chain;
        s.size = size;
        s.teeth = 17;
        s.matingTeeth = 25;
        s.strands = size == 1 ? 2 : 1;
        s.centerDistance = 500;
        const auto facts = DescribeDrive(s);
        ASSERT_TRUE(facts) << facts.error;
        EXPECT_EQ(facts.value.pitches % 2, 0);
        EXPECT_NEAR(facts.value.centerDistance, 500, 30);
        const auto first = MakeDriveWheel(s, false);
        const auto second = MakeDriveWheel(s, true);
        const auto chain = MakeBeltOrChain(s);
        ExpectGood(first, "sprocket");
        ExpectGood(second, "sprocket");
        ExpectGood(chain, "chain");
        EXPECT_LT(Shared(first.value, chain.value), 0.002 * VolumeOf(chain.value)) << size;
        EXPECT_LT(Shared(second.value, chain.value), 0.002 * VolumeOf(chain.value)) << size;
    }
}

TEST(DriveTest, WhatCannotWorkIsSaid) {
    DriveSpec s;
    s.centerDistance = 100;
    EXPECT_FALSE(DescribeDrive(s)) << "the pulleys touch";
    s = {};
    s.size = 99;
    EXPECT_FALSE(MakeBeltOrChain(s));
    s = {};
    s.diameter = 50;
    EXPECT_FALSE(DescribeDrive(s).value.note.empty()) << "too small for the belt";
    EXPECT_FALSE(MakeDriveWheel(s, false, {60, 0, 0, false})) << "the bore is too wide";
}

// --- Cams, splines and seals ---

#include "spark3d/generators/cams.hpp"
#include "spark3d/generators/seals.hpp"
#include "spark3d/generators/splines.hpp"

namespace {

/// The solid touches a roller there: a slightly smaller one is free, and a slightly larger one is not.
void ExpectTouches(const Shape& cam, const spark3d::kernel::Vec3& at, const spark3d::kernel::Vec3& along, double radius, const std::string& what) {
    const auto roller = [&](double r) {
        return KernelAdapter::MakeCylinder(r, 4.0, {{at.x - 2.0 * along.x, at.y - 2.0 * along.y, at.z - 2.0 * along.z}, along}).value;
    };
    EXPECT_LT(Shared(cam, roller(radius - 0.05)), 1e-4) << what;
    EXPECT_GT(Shared(cam, roller(radius + 0.05)), 1e-4) << what;
}

} // namespace

TEST(CamTest, TheRollerFollowsTheMotion) {
    for (const auto motion : {CamMotion::Cycloidal, CamMotion::Harmonic, CamMotion::Polynomial, CamMotion::Parabolic, CamMotion::Uniform}) {
        CamSpec s;
        s.motion = motion;
        s.offset = motion == CamMotion::Harmonic ? 5.0 : 0.0;
        EXPECT_NEAR(CamLift(s, 0), 0, 1e-9);
        EXPECT_NEAR(CamLift(s, 60), 5, 1e-9);
        EXPECT_NEAR(CamLift(s, 150), 10, 1e-9);
        EXPECT_NEAR(CamLift(s, 240), 5, 1e-9);
        EXPECT_NEAR(CamLift(s, 330), 0, 1e-9);
        const auto cam = MakeCam(s, {12, 24, 8, true});
        ExpectGood(cam, "disc");
        for (const double degrees : {40.0, 60.0, 150.0, 265.0, 340.0}) {
            const double a = degrees * std::numbers::pi / 180.0;
            const double y = std::sqrt(900.0 - s.offset * s.offset) + CamLift(s, degrees);
            ExpectTouches(cam.value, {y * std::cos(a) - s.offset * std::sin(a), y * std::sin(a) + s.offset * std::cos(a), 6.0}, {0, 0, 1}, 5.0,
                          "at " + std::to_string(degrees) + " with motion " + std::to_string(static_cast<int>(motion)));
        }
    }
}

TEST(CamTest, PlatesAndDrumsWorkToo) {
    CamSpec s;
    s.kind = CamKind::Linear;
    const auto plate = MakeCam(s);
    ExpectGood(plate, "plate");
    ExpectTouches(plate.value, {200.0 * 60 / 360, 25.0 + 5.0 + 5.0, 6.0}, {0, 0, 1}, 5.0, "plate");
    s = {};
    s.kind = CamKind::Cylinder;
    s.base = 30;
    s.width = 40;
    const auto drum = MakeCam(s, {15, 0, 0, false});
    ExpectGood(drum, "drum");
    const double a = std::numbers::pi / 3.0;
    ExpectTouches(drum.value, {29.0 * std::cos(a), 29.0 * std::sin(a), 20.0}, {std::cos(a), std::sin(a), 0}, 5.0, "drum");
}

TEST(CamTest, ItSaysWhatIsWrong) {
    CamSpec s;
    const auto facts = DescribeCam(s);
    ASSERT_TRUE(facts) << facts.error;
    // tan = speed / distance, and the largest speed of a cycloid is twice the average
    EXPECT_NEAR(facts.value.largestPressureAngle, 15.5, 1.0);
    s.roller = 40;
    s.base = 5;
    s.lift = 40;
    s.rise = 40;
    EXPECT_TRUE(DescribeCam(s).value.undercut);
    EXPECT_FALSE(MakeCam(s));
    s = {};
    s.rise = 300;
    EXPECT_FALSE(DescribeCam(s)) << "more than a full turn";
}

TEST(SplineTest, ShaftAndHubFitTogether) {
    std::vector<SplineSpec> specs;
    for (int size = 0; size < static_cast<int>(ParallelSplines().size()); size += 7) {
        specs.push_back({SplineKind::Parallel, size});
    }
    for (int teeth : {8, 12, 30}) {
        SplineSpec s;
        s.kind = SplineKind::Involute;
        s.teeth = teeth;
        specs.push_back(s);
    }
    for (const auto& s : specs) {
        const std::string what = std::to_string(static_cast<int>(s.kind)) + " " + std::to_string(s.size) + " " + std::to_string(s.teeth);
        const auto shaft = MakeSplineShaft(s, 20);
        const auto hole = MakeSplineHole(s, 20);
        ExpectGood(shaft, what);
        ExpectGood(hole, what);
        const auto left = KernelAdapter::Boolean(shaft.value, hole.value, BooleanOp::Cut);
        EXPECT_LT(left ? VolumeOf(left.value) : 0.0, 1e-3 * VolumeOf(shaft.value)) << what << ": the shaft is thicker than the hole";
        EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(shaft.value).value.max.x, 0.5 * DescribeSpline(s).value.shaftOuter, 0.3 * s.module) << what;
    }
    EXPECT_EQ(ParallelSplines()[static_cast<std::size_t>(NearestSpline(40, true))].outer, 40);
}

TEST(SealTest, TheRingLiesInItsGroove) {
    for (const auto use : {SealUse::Static, SealUse::Moving, SealUse::Flat}) {
        for (const bool inBore : {false, true}) {
            for (const double thickness : {1.78, 3.0, 5.33}) {
                const auto groove = MakeSealGroove(50, thickness, use, inBore);
                const auto ring = MakeSealRing(50, thickness, use, inBore);
                ExpectGood(groove, "groove");
                ExpectGood(ring, "ring");
                const auto g = GrooveFor(thickness, use).value;
                EXPECT_GT(g.squeeze, 8);
                EXPECT_LT(g.squeeze, 30);
                EXPECT_LT(g.fill, 90);
                const auto box = KernelAdapter::ComputeBoundingBox(ring.value).value;
                const double r = 0.5 * thickness;
                EXPECT_NEAR(box.max.x, use == SealUse::Flat ? 25 + r : inBore ? 25 + g.depth : 25 - g.depth + thickness, 0.01);
                // What sticks out of the groove is what gets pressed.
                const auto out = KernelAdapter::Boolean(ring.value, groove.value, BooleanOp::Cut);
                EXPECT_LT(out ? VolumeOf(out.value) : 0.0, 0.25 * VolumeOf(ring.value));
            }
        }
    }
    EXPECT_FALSE(MakeSealRing(5, 5.33, SealUse::Static, false));
}
