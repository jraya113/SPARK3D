// Gears, racks, screws, cams and slots in the constraint solver.
#include "spark3d/assembly/constraint_solver.hpp"
#include "spark3d/assembly/datum.hpp"
#include "spark3d/assembly/outline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

namespace {

using namespace spark3d::assembly;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec2;
using spark3d::kernel::Vec3;
using Form = Datum::Form;

constexpr double kDegree = std::numbers::pi / 180.0;

const RigidPart kFrame{{}, true, {{-100, -100, 0}, {100, 100, 10}}};
const RigidPart kWheel{{}, false, {{-20, -20, 0}, {20, 20, 10}}};
Datum Axis(double x, double z = 1.0) { return {Form::Axis, {x, 0, 0}, {0, 0, z}, {1, 0, 0}, 3}; }
const Datum kAlongX{Form::Axis, {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, 3};

PartConstraint Joint(ConstraintKind kind, int a, const Datum& first, int b, const Datum& second) {
    PartConstraint c;
    c.kind = kind;
    c.a = a;
    c.b = b;
    c.first = first;
    c.second = second;
    return c;
}

PartConstraint Link(ConstraintKind kind, int first, int second = -1) {
    PartConstraint c;
    c.kind = kind;
    c.firstJoint = first;
    c.secondJoint = second;
    return c;
}

/// Where the X axis of a part points in the plane of the frame, in degrees.
double Turned(const RigidPart& part) { return std::atan2(part.place.xDir.y, part.place.xDir.x) / kDegree; }
void ExpectAngle(double angle, double wanted) { EXPECT_NEAR(std::remainder(angle - wanted, 360.0), 0.0, 1e-4) << angle; }

TEST(MotionSolverTest, GearsTurnAgainstEachOtherByTheirTeeth) {
    auto gears = Link(ConstraintKind::Gear, 0, 1);
    gears.firstCount = 20;
    gears.secondCount = 50;
    // The second joint names the wheel first, and its axis points down: only the wheels count.
    std::vector<PartConstraint> all{Joint(ConstraintKind::Rotational, 0, Axis(0), 1, Axis(0)),
                                    Joint(ConstraintKind::Rotational, 2, Axis(0, -1), 0, Axis(70, -1)), gears};
    std::vector<RigidPart> parts{kFrame, kWheel, kWheel};
    parts[2].place.origin = {70, 0, 0};
    for (const double angle : {30.0, 180.0, 400.0, 1000.0}) { // Also in large steps and over full turns
        all[0].driven = true;
        all[0].angleDeg = angle;
        ConstraintSolver solver(parts, all);
        ASSERT_TRUE(solver.Solve()) << solver.ErrorOf(2);
        ExpectAngle(Turned(solver.Parts()[1]), angle);
        ExpectAngle(Turned(solver.Parts()[2]), -angle * 20.0 / 50.0);
        parts = solver.Parts();
        all[2].phaseDeg = solver.PhaseOf(2);
    }
    all[2].flipped = true; // A belt
    all[2].phaseDeg.reset();
    all[0].driven = false;
    ConstraintSolver belt({kFrame, kWheel, parts[2]}, all);
    ASSERT_TRUE(belt.Solve());
    EXPECT_EQ(belt.Freedom(), (std::vector<int>{0, 1, 1}));
    const double before = Turned(belt.Parts()[2]);
    belt.Drag(1, {20, 0, 0}, {0, 100, 0}); // A quarter turn, by hand
    EXPECT_NEAR(Turned(belt.Parts()[1]), 90.0, 10.0);
    ExpectAngle(Turned(belt.Parts()[2]), before + Turned(belt.Parts()[1]) * 20.0 / 50.0);
}

TEST(MotionSolverTest, GearTrainsPassTheMotionOn) {
    std::vector<RigidPart> parts{kFrame};
    std::vector<PartConstraint> all;
    for (int i = 1; i <= 3; ++i) {
        parts.push_back(kWheel);
        parts.back().place.origin = {i * 40.0, 0, 0};
        all.push_back(Joint(ConstraintKind::Rotational, 0, Axis(i * 40.0), i, Axis(0)));
    }
    for (int i = 0; i < 2; ++i) {
        all.push_back(Link(ConstraintKind::Gear, i, i + 1));
        all.back().firstCount = i == 0 ? 10 : 30;
        all.back().secondCount = i == 0 ? 30 : 60;
    }
    all[2].driven = true; // From the last wheel backwards
    all[2].angleDeg = 500.0;
    ConstraintSolver solver(parts, all);
    ASSERT_TRUE(solver.Solve());
    ExpectAngle(Turned(solver.Parts()[2]), -1000.0);
    ExpectAngle(Turned(solver.Parts()[1]), 3000.0);
}

TEST(MotionSolverTest, RacksAndScrewsTurnMotionIntoASlide) {
    auto rack = Link(ConstraintKind::Rack, 0, 1);
    rack.pitch = 50.0;
    std::vector<PartConstraint> all{Joint(ConstraintKind::Rotational, 0, Axis(0), 1, Axis(0)),
                                    Joint(ConstraintKind::Slider, 0, kAlongX, 2, kAlongX), rack};
    all[0].driven = true;
    all[0].angleDeg = 900.0;
    ConstraintSolver turned({kFrame, kWheel, kWheel}, all);
    ASSERT_TRUE(turned.Solve()) << turned.ErrorOf(2);
    EXPECT_NEAR(turned.Parts()[2].place.origin.x, 125.0, 1e-4);
    all[0].driven = false;
    all[1].driven = true; // The rack moves the wheel.
    all[1].offset = -12.5;
    all[2].phaseDeg = 0.0;
    ConstraintSolver pushed(turned.Parts(), all);
    ASSERT_TRUE(pushed.Solve());
    ExpectAngle(Turned(pushed.Parts()[1]), -90.0);

    auto screw = Link(ConstraintKind::Screw, 0);
    screw.pitch = 2.0;
    std::vector<PartConstraint> thread{Joint(ConstraintKind::Cylindrical, 0, Axis(0), 1, Axis(0)), screw};
    ConstraintSolver nut({kFrame, kWheel}, thread);
    ASSERT_TRUE(nut.Solve());
    EXPECT_EQ(nut.Freedom()[1], 1);
    nut.Drag(1, {20, 0, 0}, {0, 100, 0});
    EXPECT_NEAR(Turned(nut.Parts()[1]), 90.0, 10.0);
    EXPECT_NEAR(nut.Parts()[1].place.origin.z, Turned(nut.Parts()[1]) / 360.0 * 2.0, 1e-5) << "a right-handed screw goes along its axis";
}

TEST(MotionSolverTest, MistakesAreExplained) {
    const std::vector<PartConstraint> joints{Joint(ConstraintKind::Rotational, 0, Axis(0), 1, Axis(0)),
                                             Joint(ConstraintKind::Slider, 0, kAlongX, 2, kAlongX)};
    const auto error = [&](const PartConstraint& link) {
        auto all = joints;
        all.push_back(link);
        ConstraintSolver solver({kFrame, kWheel, kWheel}, all);
        EXPECT_FALSE(solver.Solve());
        return solver.ErrorOf(2);
    };
    EXPECT_NE(error(Link(ConstraintKind::Gear, 0, 1)).find("turns"), std::string::npos);
    EXPECT_NE(error(Link(ConstraintKind::Gear, 0, 7)).find("joints first"), std::string::npos);
    EXPECT_NE(error(Link(ConstraintKind::Gear, 0, 0)).find("different"), std::string::npos);
    EXPECT_NE(error(Link(ConstraintKind::Screw, 0)).find("cylindrical"), std::string::npos);
    auto half = Link(ConstraintKind::Gear, 0, 0);
    half.firstCount = 10.5;
    auto all = joints;
    all[1] = Joint(ConstraintKind::Rotational, 0, Axis(50), 2, Axis(0));
    half.secondJoint = 1;
    all.push_back(half);
    ConstraintSolver solver({kFrame, kWheel, kWheel}, all);
    EXPECT_FALSE(solver.Solve());
    EXPECT_NE(solver.ErrorOf(2).find("whole"), std::string::npos);
}

// --- Cams and slots, on real shapes ---

int FaceWith(const Shape& shape, spark3d::kernel::FaceSurfaceType type) {
    const auto faces = KernelAdapter::EnumerateFaces(shape);
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (faces[i].surfaceType == type) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

TEST(MotionSolverTest, CamsLiftTheirFollower) {
    // A round disk of radius 20 that turns around a point 5 beside its middle
    const auto disk = KernelAdapter::MakeCylinder(20, 10, {{5, 0, 0}, {0, 0, 1}});
    ASSERT_TRUE(disk);
    const auto outline = OutlineAt(disk.value, false, FaceWith(disk.value, spark3d::kernel::FaceSurfaceType::Cylinder));
    ASSERT_TRUE(outline) << outline.error;
    EXPECT_TRUE(outline.value->materialInside);

    for (const bool flat : {false, true}) {
        const Datum follower = flat ? Datum{Form::Plane, {0, 0, 0}, {-1, 0, 0}, {0, 1, 0}, 0} : Axis(0); // A roller of radius 3
        auto cam = Joint(ConstraintKind::Cam, 1, {}, 2, follower);
        cam.outline = outline.value;
        std::vector<PartConstraint> all{Joint(ConstraintKind::Rotational, 0, Axis(0), 1, Axis(0)),
                                        Joint(ConstraintKind::Slider, 0, kAlongX, 2, kAlongX), cam};
        std::vector<RigidPart> parts{kFrame, kWheel, kWheel};
        parts[2].place.origin = {40, 0, 0};
        for (int angle = 0; angle <= 360; angle += 20) {
            all[0].driven = true;
            all[0].angleDeg = angle;
            ConstraintSolver solver(parts, all);
            ASSERT_TRUE(solver.Solve()) << angle << solver.ErrorOf(2);
            parts = solver.Parts();
            const double x = 5 * std::cos(angle * kDegree);
            const double y = 5 * std::sin(angle * kDegree);
            EXPECT_NEAR(parts[2].place.origin.x, flat ? x + 20 : x + std::sqrt(23.0 * 23.0 - y * y), 3e-4) << angle;
        }
        // Pushing the follower does not turn the cam into it, and the cam can be turned by hand.
        all[0].driven = false;
        ConstraintSolver loose(parts, all);
        ASSERT_TRUE(loose.Solve());
        loose.Drag(1, {20, 0, 0}, {0, 100, 0});
        const double turned = Turned(loose.Parts()[1]) * kDegree;
        EXPECT_NEAR(turned / kDegree, 90.0, 10.0);
        const double x = 5 * std::cos(turned);
        const double y = 5 * std::sin(turned);
        EXPECT_NEAR(loose.Parts()[2].place.origin.x, flat ? x + 20 : x + std::sqrt(23.0 * 23.0 - y * y), 3e-4);
    }
}

/// A plate with a slot of 40 x 10 around its middle.
Shape SlottedPlate() {
    const auto plate = KernelAdapter::MakeBox(100, 100, 10, {-50, -50, 0});
    auto tool = KernelAdapter::MakeBox(30, 10, 12, {-15, -5, -1});
    for (const double x : {-15.0, 15.0}) {
        const auto end = KernelAdapter::MakeCylinder(5, 12, {{x, 0, -1}, {0, 0, 1}});
        tool = KernelAdapter::Boolean(tool.value, end.value, BooleanOp::Fuse);
    }
    const auto cut = KernelAdapter::Boolean(plate.value, tool.value, BooleanOp::Cut);
    EXPECT_TRUE(cut) << cut.error;
    return cut.value;
}

TEST(MotionSolverTest, PinsStayInTheirSlot) {
    const Shape plate = SlottedPlate();
    const auto slot = SlotAt(plate, false, FaceWith(plate, spark3d::kernel::FaceSurfaceType::Cylinder));
    ASSERT_TRUE(slot) << slot.error;
    EXPECT_FALSE(slot.value->closed);
    EXPECT_NEAR(std::hypot(slot.value->points.front().u - slot.value->points.back().u,
                           slot.value->points.front().v - slot.value->points.back().v), 30.0, 1e-6);
    const auto hole = OutlineAt(plate, false, FaceWith(plate, spark3d::kernel::FaceSurfaceType::Cylinder));
    ASSERT_TRUE(hole);
    EXPECT_FALSE(hole.value->materialInside);
    EXPECT_FALSE(SlotAt(KernelAdapter::MakeBox(10, 10, 10).value, false, 0));

    auto pin = Joint(ConstraintKind::Slot, 0, {}, 1, Axis(0));
    pin.outline = slot.value;
    RigidPart bolt = kWheel;
    bolt.place.origin = {3, 20, 4};
    ConstraintSolver solver({kFrame, bolt}, {pin});
    ASSERT_TRUE(solver.Solve()) << solver.ErrorOf(0);
    EXPECT_NEAR(solver.Parts()[1].place.origin.y, 0.0, 1e-4);
    EXPECT_NEAR(solver.Parts()[1].place.origin.x, 3.0, 1e-2);
    solver.Drag(1, {}, {10, 30, 4});
    EXPECT_NEAR(solver.Parts()[1].place.origin.x, 10.0, 1e-2);
    solver.Drag(1, {}, {80, 0, 4});
    EXPECT_NEAR(solver.Parts()[1].place.origin.x, 15.0, 1e-2) << "it stops at the end";
    EXPECT_NEAR(solver.Parts()[1].place.origin.y, 0.0, 1e-4);
}

TEST(MotionSolverTest, ACrankMovesAYoke) {
    // The yoke slides along X and has a slot along Y, in which the pin of the crank runs.
    const Shape plate = SlottedPlate();
    auto pin = Joint(ConstraintKind::Slot, 2, {}, 1, Axis(12));
    pin.outline = SlotAt(plate, false, FaceWith(plate, spark3d::kernel::FaceSurfaceType::Cylinder)).value;
    std::vector<PartConstraint> all{Joint(ConstraintKind::Rotational, 0, Axis(0), 1, Axis(0)),
                                    Joint(ConstraintKind::Slider, 0, kAlongX, 2, {Form::Axis, {}, {0, -1, 0}, {1, 0, 0}, 0}), pin};
    std::vector<RigidPart> parts{kFrame, kWheel, kFrame};
    parts[2].fixed = false;
    parts[2].place = {{12, 0, 0}, {0, 0, 1}, {0, 1, 0}};
    for (int angle = 0; angle <= 360; angle += 30) {
        all[0].driven = true;
        all[0].angleDeg = angle;
        ConstraintSolver solver(parts, all);
        ASSERT_TRUE(solver.Solve()) << angle;
        parts = solver.Parts();
        EXPECT_NEAR(parts[2].place.origin.x, 12 * std::cos(angle * kDegree), 1e-4) << angle;
    }
}

} // namespace
