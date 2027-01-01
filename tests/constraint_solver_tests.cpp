#include "spark3d/assembly/constraint_solver.hpp"
#include "spark3d/assembly/datum.hpp"
#include "spark3d/assembly/explode.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

namespace {

using namespace spark3d::assembly;
using spark3d::kernel::Plane3;
using spark3d::kernel::Vec3;
using Form = Datum::Form;

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 At(const Plane3& place, const Vec3& p) {
    const Vec3& x = place.xDir;
    const Vec3& z = place.normal;
    const Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
    return {place.origin.x + x.x * p.x + y.x * p.y + z.x * p.z, place.origin.y + x.y * p.x + y.y * p.y + z.y * p.z,
            place.origin.z + x.z * p.x + y.z * p.y + z.z * p.z};
}

void ExpectNear(const Vec3& a, const Vec3& b, double tolerance = 1e-5) {
    EXPECT_NEAR(a.x, b.x, tolerance);
    EXPECT_NEAR(a.y, b.y, tolerance);
    EXPECT_NEAR(a.z, b.z, tolerance);
}

/// A block of 40 x 30 x 10 from its origin on.
RigidPart Block(const Plane3& place, bool fixed = false) { return {place, fixed, {{0, 0, 0}, {40, 30, 10}}}; }

const Datum kTop{Form::Plane, {20, 15, 10}, {0, 0, 1}, {1, 0, 0}, 0};
const Datum kBottom{Form::Plane, {20, 15, 0}, {0, 0, -1}, {1, 0, 0}, 0};
const Datum kRight{Form::Plane, {40, 15, 5}, {1, 0, 0}, {0, 1, 0}, 0};
const Datum kFront{Form::Plane, {20, 0, 5}, {0, -1, 0}, {1, 0, 0}, 0};
const Datum kHole{Form::Axis, {10, 10, 5}, {0, 0, 1}, {1, 0, 0}, 3};
const Datum kHole2{Form::Axis, {30, 10, 5}, {0, 0, 1}, {1, 0, 0}, 3};
const Datum kRim{Form::Circle, {10, 10, 10}, {0, 0, 1}, {1, 0, 0}, 0};
const Datum kRimBelow{Form::Circle, {10, 10, 0}, {0, 0, -1}, {1, 0, 0}, 0};

PartConstraint Make(ConstraintKind kind, int a, const Datum& first, int b, const Datum& second) {
    PartConstraint c;
    c.kind = kind;
    c.a = a;
    c.b = b;
    c.first = first;
    c.second = second;
    return c;
}

const Plane3 kAside{{70, 20, 35}, {0.6, 0.0, 0.8}, {0.8, 0.0, -0.6}};

TEST(ConstraintSolverTest, MatedFacesMeetAndNothingElseMoves) {
    ConstraintSolver solver({Block({}, true), Block({{100, 5, 60}})}, {Make(ConstraintKind::Mate, 0, kTop, 1, kBottom)});
    ASSERT_TRUE(solver.Solve()) << solver.ErrorOf(0);
    ExpectNear(solver.Parts()[0].place.origin, {0, 0, 0}, 0.0);
    ExpectNear(solver.Parts()[1].place.origin, {100, 5, 10});
    EXPECT_EQ(solver.Freedom(), (std::vector<int>{0, 3}));

    // A second run changes no bit.
    const auto before = solver.Parts()[1].place;
    ConstraintSolver again(solver.Parts(), {Make(ConstraintKind::Mate, 0, kTop, 1, kBottom)});
    ASSERT_TRUE(again.Solve());
    EXPECT_EQ(again.Parts()[1].place.origin.x, before.origin.x);
    EXPECT_EQ(again.Parts()[1].place.xDir.y, before.xDir.y);
}

TEST(ConstraintSolverTest, TheFirstOfTwoFreePartsStays) {
    ConstraintSolver solver({Block({{0, 0, 3}}), Block({{70, 30, 25}})}, {Make(ConstraintKind::Flush, 1, kTop, 0, kTop)});
    ASSERT_TRUE(solver.Solve()) << solver.ErrorOf(0);
    ExpectNear(solver.Parts()[0].place.origin, {0, 0, 3}, 0.0);
    ExpectNear(solver.Parts()[1].place.origin, {70, 30, 3}, 1e-3);
    ExpectNear(solver.Parts()[1].place.normal, {0, 0, 1}, 1e-7); // It has not turned.
}

TEST(ConstraintSolverTest, PartsThatFaceTheWrongWayTurnOver) {
    ConstraintSolver solver({Block({}, true), Block({{0, 0, 60}})}, {Make(ConstraintKind::Mate, 0, kTop, 1, kTop)});
    ASSERT_TRUE(solver.Solve()) << solver.ErrorOf(0);
    EXPECT_NEAR(solver.Parts()[1].place.normal.z, -1.0, 1e-7);
    EXPECT_NEAR(At(solver.Parts()[1].place, kTop.point).z, 10.0, 1e-5);
}

TEST(ConstraintSolverTest, AxesKeepADistance) {
    auto apart = Make(ConstraintKind::Mate, 0, kHole, 1, kHole);
    apart.offset = 12.0;
    for (const Plane3& start : {Plane3{}, Plane3{{70, 20, 35}}}) { // In one line, and away from each other
        ConstraintSolver solver({Block({}, true), Block(start)}, {apart});
        ASSERT_TRUE(solver.Solve()) << solver.ErrorOf(0);
        const Vec3 at = At(solver.Parts()[1].place, kHole.point);
        EXPECT_NEAR(std::hypot(at.x - 10.0, at.y - 10.0), 12.0, 1e-5);
        EXPECT_NEAR(std::abs(solver.Parts()[1].place.normal.z), 1.0, 1e-7);
        EXPECT_EQ(solver.Freedom()[1], 3); // Around both axes and along them
    }
}

TEST(ConstraintSolverTest, APartMovesRatherThanTurns) {
    Datum middle = kRim;
    middle.form = Form::Point;
    ConstraintSolver solver({Block({}, true), Block({{100, 60, 30}})}, {Make(ConstraintKind::Mate, 0, middle, 1, kHole)});
    ASSERT_TRUE(solver.Solve()) << solver.ErrorOf(0);
    EXPECT_GT(solver.Parts()[1].place.normal.z, 0.98);
}

TEST(ConstraintSolverTest, ThreeMatesHoldTogether) {
    std::vector<PartConstraint> all{Make(ConstraintKind::Mate, 0, kTop, 1, kBottom),
                                    Make(ConstraintKind::Flush, 0, kRight, 1, kRight),
                                    Make(ConstraintKind::Flush, 0, kFront, 1, kFront)};
    all[1].offset = 5.0;
    ConstraintSolver solver({Block({}, true), Block(kAside)}, all);
    ASSERT_TRUE(solver.Solve());
    ExpectNear(solver.Parts()[1].place.origin, {5, 0, 10});
    ExpectNear(solver.Parts()[1].place.xDir, {1, 0, 0});
    EXPECT_EQ(solver.Freedom()[1], 0);
}

TEST(ConstraintSolverTest, ConstraintsThatContradictAreNamed) {
    auto apart = Make(ConstraintKind::Mate, 0, kTop, 1, kBottom);
    apart.offset = 7.0;
    ConstraintSolver solver({Block({}, true), Block(kAside)}, {Make(ConstraintKind::Mate, 0, kTop, 1, kBottom), apart,
                                                               Make(ConstraintKind::Flush, 0, kRight, 1, kRight)});
    EXPECT_FALSE(solver.Solve());
    EXPECT_TRUE(solver.ErrorOf(0).empty());
    EXPECT_FALSE(solver.ErrorOf(1).empty());
    EXPECT_TRUE(solver.ErrorOf(2).empty());
    EXPECT_NEAR(solver.Parts()[1].place.origin.z, 10.0, 1e-5);
}

TEST(ConstraintSolverTest, TheConstraintInTheWayIsFound) {
    // The height was given twice. The other two have nothing to do with it.
    auto apart = Make(ConstraintKind::Mate, 0, kTop, 1, kBottom);
    apart.offset = 7.0;
    ConstraintSolver solver({Block({}, true), Block({{100, 5, 60}})},
                            {Make(ConstraintKind::Flush, 0, kRight, 1, kRight), Make(ConstraintKind::Mate, 0, kTop, 1, kBottom),
                             Make(ConstraintKind::Flush, 0, kFront, 1, kFront), apart});
    EXPECT_FALSE(solver.Solve());
    EXPECT_FALSE(solver.ErrorOf(3).empty());
    EXPECT_EQ(solver.ConflictsOf(3), (std::vector<std::size_t>{1}));
    EXPECT_TRUE(solver.ConflictsOf(1).empty());
    ExpectNear(solver.Parts()[1].place.origin, {0, 0, 10}); // Looking for it moves nothing.
}

TEST(ConstraintSolverTest, AnglesAndTangents) {
    auto angle = Make(ConstraintKind::Angle, 0, kTop, 1, kTop);
    for (const double wanted : {0.0, 30.0, 90.0, 180.0}) {
        angle.angleDeg = wanted;
        ConstraintSolver solver({Block({}, true), Block({{0, 0, 60}})}, {angle});
        ASSERT_TRUE(solver.Solve()) << wanted;
        EXPECT_NEAR(solver.Parts()[1].place.normal.z, std::cos(wanted * std::acos(-1.0) / 180.0), 1e-6);
    }

    const Datum shaft{Form::Axis, {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, 8};
    ConstraintSolver onFace({Block({}, true), Block(kAside)}, {Make(ConstraintKind::Tangent, 0, kTop, 1, shaft)});
    ASSERT_TRUE(onFace.Solve());
    EXPECT_NEAR(onFace.Parts()[1].place.origin.z, 18.0, 1e-5);
    EXPECT_NEAR(onFace.Parts()[1].place.xDir.z, 0.0, 1e-6);
    EXPECT_EQ(onFace.Freedom()[1], 4);

    ConstraintSolver rollers({Block({}, true), Block(kAside)}, {Make(ConstraintKind::Tangent, 0, shaft, 1, shaft)});
    ASSERT_TRUE(rollers.Solve());
    const auto& o = rollers.Parts()[1].place.origin;
    EXPECT_NEAR(std::hypot(o.y, o.z), 16.0, 1e-5);

    ConstraintSolver wrong({Block({}, true), Block(kAside)}, {Make(ConstraintKind::Tangent, 0, kTop, 1, kTop)});
    EXPECT_FALSE(wrong.Solve());
    EXPECT_NE(wrong.ErrorOf(0).find("cylinder"), std::string::npos);
}

TEST(ConstraintSolverTest, AnAngleIsDrivenAllTheWayAround) {
    // The second block turns on a hinge along Y, held by the angle between the two tops.
    const Datum hinge{Form::Axis, {0, 15, 0}, {0, 1, 0}, {1, 0, 0}, 0};
    auto angle = Make(ConstraintKind::Angle, 0, kTop, 1, kTop);
    ConstraintSolver solver({Block({}, true), Block({})}, {Make(ConstraintKind::Rotational, 0, hinge, 1, hinge), angle});
    ASSERT_TRUE(solver.Solve()) << solver.ErrorOf(1);
    double turned = 0.0;
    Vec3 last = solver.Parts()[1].place.xDir;
    for (double at = 5.0; at <= 540.0; at += 5.0) {
        ASSERT_TRUE(solver.Drive(1, DrivenValue::Angle, at)) << at;
        const Vec3& now = solver.Parts()[1].place.xDir;
        const double step = std::atan2(last.z * now.x - last.x * now.z, Dot(last, now)) * 57.29577951308232; // Around Y
        turned += step;
        EXPECT_NEAR(std::abs(step), 5.0, 1e-3) << at;
        last = now;
        ExpectNear(solver.Parts()[1].place.origin, {0, 0, 0}, 1e-3);
    }
    EXPECT_NEAR(std::abs(turned), 540.0, 0.1);
}

TEST(ConstraintSolverTest, ADrivenJointTakesItsLinkAlong) {
    const Datum here{Form::Axis, {10, 10, 10}, {0, 0, 1}, {1, 0, 0}, 0};
    auto gear = PartConstraint{};
    gear.kind = ConstraintKind::Gear;
    gear.firstJoint = 0;
    gear.secondJoint = 1;
    gear.firstCount = 10;
    gear.secondCount = 20;
    ConstraintSolver solver({Block({}, true), Block({}), Block({})},
                            {Make(ConstraintKind::Rotational, 0, here, 1, here), Make(ConstraintKind::Rotational, 0, kHole2, 2, kHole2), gear});
    ASSERT_TRUE(solver.Solve());
    const double before = solver.PositionOf(1).turnDeg;
    for (double at = 5.0; at <= 90.0; at += 5.0) {
        ASSERT_TRUE(solver.Drive(0, DrivenValue::Angle, at)) << at;
    }
    EXPECT_NEAR(solver.PositionOf(0).turnDeg, 90.0, 1e-3);
    EXPECT_NEAR(std::abs(solver.PositionOf(1).turnDeg - before), 45.0, 1e-3);
}

TEST(ConstraintSolverTest, TheFreeMotionsOfAPartAreNamed) {
    { // On a table: it slides both ways and turns around its middle.
        ConstraintSolver solver({Block({}, true), Block({{100, 5, 60}})}, {Make(ConstraintKind::Mate, 0, kTop, 1, kBottom)});
        ASSERT_TRUE(solver.Solve());
        const auto motions = solver.Motions()[1];
        ASSERT_EQ(motions.slides.size(), 2U);
        ASSERT_EQ(motions.turns.size(), 1U);
        ExpectNear({std::abs(motions.slides[0].x), std::abs(motions.slides[1].y), 0}, {1, 1, 0});
        EXPECT_NEAR(std::abs(motions.turns[0].axis.z), 1.0, 1e-6);
        EXPECT_NEAR(motions.turns[0].point.x, 120.0, 1e-3);
        EXPECT_NEAR(motions.turns[0].point.y, 20.0, 1e-3);
    }
    { // On a hinge that is not in its middle
        ConstraintSolver solver({Block({}, true), Block(kAside)}, {Make(ConstraintKind::Insert, 0, kRim, 1, kRimBelow)});
        ASSERT_TRUE(solver.Solve());
        const auto motions = solver.Motions()[1];
        EXPECT_TRUE(motions.slides.empty());
        ASSERT_EQ(motions.turns.size(), 1U);
        EXPECT_NEAR(motions.turns[0].point.x, 10.0, 1e-3);
        EXPECT_NEAR(motions.turns[0].point.y, 10.0, 1e-3);
    }
    ConstraintSolver free({Block(kAside)}, {});
    ASSERT_TRUE(free.Solve());
    EXPECT_EQ(free.Motions()[0].slides.size(), 3U);
    EXPECT_EQ(free.Motions()[0].turns.size(), 3U);
}

TEST(ConstraintSolverTest, SymmetryMirrorsInAPlane) {
    const auto symmetric = [](const Datum& first, const Datum& second) {
        auto c = Make(ConstraintKind::Symmetry, 0, first, 1, second);
        c.c = 2;
        c.third = {Form::Plane, {}, {1, 0, 0}, {0, 1, 0}, 0}; // The YZ plane of the assembly
        return c;
    };
    const Datum left{Form::Plane, {0, 15, 5}, {-1, 0, 0}, {0, 1, 0}, 0};
    const Plane3 beside{{10, 0, 0}, {0, 0, 1}, {1, 0, 0}};
    {
        ConstraintSolver solver({Block(beside, true), Block(kAside), {{}, true, {}}}, {symmetric(left, kRight)});
        ASSERT_TRUE(solver.Solve()) << solver.ErrorOf(0);
        const auto& place = solver.Parts()[1].place;
        EXPECT_NEAR(At(place, kRight.point).x, -10.0, 1e-5);
        EXPECT_NEAR(place.xDir.x, 1.0, 1e-7); // It looks at the plane, as the other one does.
        EXPECT_EQ(solver.Freedom()[1], 3);
    }
    {
        ConstraintSolver solver({Block(beside, true), Block(kAside), {{}, true, {}}}, {symmetric(kHole, kHole2)});
        ASSERT_TRUE(solver.Solve()) << solver.ErrorOf(0);
        ExpectNear({At(solver.Parts()[1].place, kHole2.point).x, 0, 0}, {-20, 0, 0});
    }
    { // Two free parts
        ConstraintSolver solver({Block(beside), Block({{-90, 0, 0}}), {{}, true, {}}}, {symmetric(left, kRight)});
        ASSERT_TRUE(solver.Solve()) << solver.ErrorOf(0);
        EXPECT_NEAR(At(solver.Parts()[0].place, left.point).x, -At(solver.Parts()[1].place, kRight.point).x, 1e-5);
    }
    ConstraintSolver mixed({Block(beside, true), Block(kAside), {{}, true, {}}}, {symmetric(left, kHole)});
    EXPECT_FALSE(mixed.Solve());
}

TEST(ConstraintSolverTest, EachJointLeavesItsOwnMotion) {
    const std::vector<std::pair<ConstraintKind, int>> joints{
        {ConstraintKind::Rigid, 0},  {ConstraintKind::Rotational, 1}, {ConstraintKind::Insert, 1},
        {ConstraintKind::Slider, 1}, {ConstraintKind::Cylindrical, 2}, {ConstraintKind::Planar, 3},
        {ConstraintKind::Ball, 3}};
    for (const auto& [kind, freedom] : joints) {
        ConstraintSolver solver({Block({}, true), Block(kAside)}, {Make(kind, 0, kRim, 1, kRimBelow)});
        ASSERT_TRUE(solver.Solve()) << static_cast<int>(kind);
        EXPECT_EQ(solver.Freedom()[1], freedom) << static_cast<int>(kind);
    }
    ConstraintSolver rigid({Block({}, true), Block(kAside)}, {Make(ConstraintKind::Rigid, 0, kRim, 1, kRimBelow)});
    ASSERT_TRUE(rigid.Solve());
    ExpectNear(rigid.Parts()[1].place.origin, {0, 0, 10});
    ExpectNear(rigid.Parts()[1].place.xDir, {1, 0, 0});
}

TEST(ConstraintSolverTest, JointsAreDrivenAndLimited) {
    auto joint = Make(ConstraintKind::Cylindrical, 0, kHole, 1, kHole);
    joint.driven = true;
    joint.offset = 25.0;
    joint.angleDeg = 150.0;
    ConstraintSolver solver({Block({}, true), Block({})}, {joint});
    ASSERT_TRUE(solver.Solve());
    EXPECT_NEAR(solver.PositionOf(0).slide, 25.0, 1e-5);
    EXPECT_NEAR(solver.PositionOf(0).turnDeg, 150.0, 1e-5);
    EXPECT_EQ(solver.Freedom()[1], 0);

    joint.driven = false;
    joint.slideLimits = Range{0.0, 20.0};
    joint.turnLimits = Range{170.0, 200.0}; // Past half a turn
    ConstraintSolver limited(solver.Parts(), {joint});
    ASSERT_TRUE(limited.Solve());
    EXPECT_NEAR(limited.PositionOf(0).slide, 20.0, 1e-5);
    EXPECT_NEAR(limited.PositionOf(0).turnDeg, 170.0, 1e-4); // It may end just inside of the limit.
    limited.Drag(1, {10, 10, 5}, {10, 10, 500});
    EXPECT_NEAR(limited.PositionOf(0).slide, 20.0, 1e-5);
    limited.Drag(1, {10, 10, 5}, {10, 10, 12});
    EXPECT_NEAR(limited.PositionOf(0).slide, 7.0, 1e-3);
}

TEST(ConstraintSolverTest, FreePartsAreDraggedWithoutTurning) {
    ConstraintSolver solver({Block({}, true), Block({}), Block({{0, 0, 50}})}, {Make(ConstraintKind::Mate, 0, kTop, 2, kBottom)});
    ASSERT_TRUE(solver.Solve());
    solver.Drag(1, {40, 30, 10}, {140, 30, 10});
    ExpectNear(solver.Parts()[1].place.origin, {100, 0, 0});
    solver.Drag(2, {40, 30, 10}, {90, 60, 300}); // Along the face only
    ExpectNear(solver.Parts()[2].place.origin, {50, 30, 10}, 1e-2);
    ExpectNear(solver.Parts()[2].place.xDir, {1, 0, 0}, 1e-3);
}

/// Four bars in a loop: the frame, a crank of 20, a coupler of 60 and a rocker of 40.
std::pair<std::vector<RigidPart>, std::vector<PartConstraint>> FourBars() {
    const auto pin = [](double x) { return Datum{Form::Axis, {x, 0, 0}, {0, 0, 1}, {1, 0, 0}, 2}; };
    const auto bar = [](const Plane3& place, double length, bool fixed = false) {
        return RigidPart{place, fixed, {{-5, -5, 0}, {length + 5, 5, 5}}};
    };
    return {{bar({}, 60, true), bar({{0, 0, 0}, {0, 0, 1}, {0, 1, 0}}, 20), bar({{0, 20, 0}}, 60),
             bar({{60, 0, 0}, {0, 0, 1}, {0, 1, 0}}, 40)},
            {Make(ConstraintKind::Rotational, 0, pin(0), 1, pin(0)), Make(ConstraintKind::Rotational, 1, pin(20), 2, pin(0)),
             Make(ConstraintKind::Rotational, 0, pin(60), 3, pin(0)),
             Make(ConstraintKind::Rotational, 2, pin(60), 3, pin(40))}};
}

TEST(ConstraintSolverTest, FourBarsMoveTogether) {
    auto [parts, joints] = FourBars();
    ConstraintSolver solver(parts, joints);
    ASSERT_TRUE(solver.Solve());
    EXPECT_EQ(solver.Freedom(), (std::vector<int>{0, 1, 1, 1})); // Though some of the equations say the same twice
    // Dragging the end of the crank turns it, and the others follow.
    solver.Drag(1, {20, 0, 0}, {100, 100, 0});
    ExpectNear(At(solver.Parts()[1].place, {20, 0, 0}), {20 / std::sqrt(2.0), 20 / std::sqrt(2.0), 0}, 1e-2);
    ExpectNear(At(solver.Parts()[2].place, {60, 0, 0}), At(solver.Parts()[3].place, {40, 0, 0}));

    // Driving it goes all the way round.
    parts = solver.Parts();
    for (int angle = 45; angle <= 405; angle += 15) {
        joints[0].driven = true;
        joints[0].angleDeg = angle;
        ConstraintSolver step(parts, joints);
        ASSERT_TRUE(step.Solve()) << angle;
        parts = step.Parts();
        const double r = angle * std::acos(-1.0) / 180.0;
        ExpectNear(At(parts[1].place, {20, 0, 0}), {20 * std::cos(r), 20 * std::sin(r), 0});
    }
}

TEST(ConstraintSolverTest, LongChainsAreFast) {
    std::vector<RigidPart> parts{Block({}, true)};
    std::vector<PartConstraint> all;
    for (int i = 1; i <= 30; ++i) {
        parts.push_back(Block({{i * 60.0, i * 3.0, i * 7.0}}));
        all.push_back(Make(ConstraintKind::Mate, i - 1, kTop, i, kBottom));
        all.push_back(Make(ConstraintKind::Mate, i - 1, kHole2, i, kHole));
    }
    const auto start = std::chrono::steady_clock::now();
    ConstraintSolver solver(parts, all);
    ASSERT_TRUE(solver.Solve());
    EXPECT_NEAR(solver.Parts()[30].place.origin.z, 300.0, 1e-3);
    EXPECT_EQ(solver.Freedom()[1], 1);
    solver.Drag(30, {40, 15, 5}, {0, 400, 305});
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(20));
}

TEST(DatumTest, FacesAndEdgesGiveTheirPlaneAxisOrRim) {
    using spark3d::kernel::KernelAdapter;
    const auto block = KernelAdapter::MakeBox(40, 30, 10);
    const auto drill = KernelAdapter::MakeCylinder(4, 10, {{10, 10, 0}, {0, 0, 1}});
    const auto part = KernelAdapter::Boolean(block.value, drill.value, spark3d::kernel::BooleanOp::Cut);
    ASSERT_TRUE(part) << part.error;
    int planes = 0;
    for (const auto& face : KernelAdapter::EnumerateFaces(part.value)) {
        const auto datum = DatumOfFace(part.value, face.index);
        ASSERT_TRUE(datum) << datum.error;
        if (datum.value.form == Form::Plane) {
            ++planes;
            EXPECT_GT(Dot(datum.value.direction, face.normal), 0.999);
        } else {
            EXPECT_EQ(datum.value.form, Form::Axis);
            EXPECT_NEAR(datum.value.radius, 4.0, 1e-9);
            ExpectNear(datum.value.point, {10, 10, 5});
        }
    }
    EXPECT_EQ(planes, 6);
    int rims = 0;
    for (const auto& edge : KernelAdapter::EnumerateEdges(part.value)) {
        const auto datum = DatumOfEdge(part.value, edge.index);
        ASSERT_TRUE(datum) << datum.error;
        if (datum.value.form == Form::Circle) {
            ++rims;
            EXPECT_NEAR(datum.value.direction.z, datum.value.point.z > 5.0 ? 1.0 : -1.0, 1e-9);
        }
    }
    EXPECT_EQ(rims, 2);
    EXPECT_FALSE(DatumOfFace(part.value, 99));
}

TEST(ExplodeTest, PartsLeaveInTheOrderInWhichTheyLie) {
    // A base, a gasket, a cover and a bolt through all of them near the edge, listed out of order
    const ExplodedPart base{{{0, 0, 0}, {100, 60, 20}}, true, {}};
    const ExplodedPart gasket{{{0, 0, 20}, {100, 60, 21}}, false, {}};
    const ExplodedPart cover{{{-10, -10, 21}, {110, 70, 31}}, false, {}};
    const ExplodedPart bolt{{{3, 3, 5}, {11, 11, 36}}, false, {}};
    const auto out = Explode({cover, bolt, base, gasket}, 10.0);
    ASSERT_EQ(out.size(), 4u);
    for (const auto& by : out) {
        EXPECT_NEAR(by.x, 0.0, 1e-9);
        EXPECT_NEAR(by.y, 0.0, 1e-9);
    }
    EXPECT_NEAR(out[2].z, 0.0, 1e-9);
    EXPECT_NEAR(out[3].z, 10.0, 1e-9);
    EXPECT_NEAR(out[0].z, 20.0, 1e-9);          // Behind the gasket
    EXPECT_NEAR(5.0 + out[1].z, 31.0 + 20.0 + 10.0, 1e-9); // Its tip is clear of the cover
}

TEST(ExplodeTest, ScrewsComeOutTowardTheirHeads) {
    using Role = ExplodedPart::Role;
    // Two hubs with flanges. The head of the bolt is below, and both ends lie between the ends of the hubs.
    const ExplodedPart lower{{{-30, -30, -50}, {30, 30, 0}}, true, {}};
    const ExplodedPart upper{{{-30, -30, 0}, {30, 30, 50}}, false, {}};
    const ExplodedPart bolt{{{18, -5, -20}, {28, 5, 25}}, false, spark3d::kernel::Vec3{0, 0, -1}, Role::Screw};
    const ExplodedPart nut{{{17, -6, 13}, {29, 6, 20}}, false, spark3d::kernel::Vec3{0, 0, 1}, Role::OnScrew};
    const ExplodedPart washer{{{16, -7, 12}, {30, 7, 13}}, false, spark3d::kernel::Vec3{0, 0, 1}, Role::OnScrew};
    const auto out = Explode({nut, bolt, lower, washer, upper}, 10.0);
    EXPECT_LT(25.0 + out[1].z, -50.0) << "below the lower hub";
    EXPECT_GT(out[4].z, 9.9);
    EXPECT_GT(12.0 + out[3].z, 50.0 + out[4].z) << "the washer is above the upper hub";
    EXPECT_GT(13.0 + out[0].z, 13.0 + out[3].z) << "and the nut above the washer";
}

TEST(ExplodeTest, ASunkScrewComesOutBeforeItsCover) {
    const ExplodedPart base{{{0, 0, 0}, {100, 60, 40}}, true, {}};
    const ExplodedPart cover{{{0, 0, 40}, {100, 60, 50}}, false, {}};
    const ExplodedPart screw{{{5, 5, 24}, {14, 14, 49}}, false, spark3d::kernel::Vec3{0, 0, 1}, ExplodedPart::Role::Screw};
    // This one goes on last, over the screw.
    const ExplodedPart cap{{{0, 0, 50}, {100, 60, 55}}, false, {}};
    const auto out = Explode({screw, base, cap, cover}, 10.0);
    EXPECT_GT(24.0 + out[0].z, 50.0 + out[3].z) << "above the cover";
    EXPECT_GT(50.0 + out[2].z, 49.0 + out[0].z) << "below the cap";
}

TEST(ExplodeTest, AKnownAxisDecidesTheDirection) {
    const ExplodedPart base{{{0, 0, 0}, {100, 100, 100}}, true, {}};
    ExplodedPart pin{{{90, 45, 45}, {120, 55, 55}}, false, spark3d::kernel::Vec3{-2, 0, 0}};
    EXPECT_GT(Explode({base, pin}, 5.0)[1].x, 14.9);
    // Beside the base, without an axis: away from it
    const ExplodedPart block{{{0, -40, 0}, {20, -10, 20}}, false, {}};
    EXPECT_LT(Explode({base, block}, 5.0)[1].y, -4.9);
    EXPECT_NEAR(Explode({base}, 5.0)[0].x, 0.0, 0.0);
}

TEST(ExplodeTest, ABoxThatCouldNotBeMeasuredDoesNoHarm) {
    const double none = std::numeric_limits<double>::quiet_NaN();
    const ExplodedPart base{{{0, 0, 0}, {100, 100, 100}}, true, {}};
    const ExplodedPart broken{{{none, none, none}, {none, none, none}}, false, {}};
    const ExplodedPart lid{{{0, 0, 100}, {100, 100, 110}}, false, {}};
    const auto out = Explode({base, broken, lid}, 5.0);
    ASSERT_EQ(out.size(), 3u);
    EXPECT_GE(out[2].z, 5.0) << "the other parts still come apart";
    EXPECT_TRUE(std::isfinite(out[2].z));
    EXPECT_EQ(std::hypot(out[1].x, out[1].y, out[1].z), 0.0) << "it stays";
    const auto alone = Explode({base, lid}, 5.0);
    EXPECT_EQ(out[2].z, alone[1].z) << "the others move as if it were not there";
}

} // namespace
