// The engine that moves parts under forces, against results from the textbook.
#include "spark3d/motion/holds.hpp"
#include "spark3d/motion/motion_engine.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

using namespace spark3d::motion;
using spark3d::assembly::ConstraintKind;
using spark3d::assembly::Datum;
using spark3d::assembly::PartConstraint;
using spark3d::assembly::Range;

namespace {

constexpr double kG = 9810.0;

/// A block with its middle at `at`
Body Block(Vec3 at, Vec3 size, double kg, bool fixed = false) {
    Body b;
    b.place.origin = at;
    b.massKg = kg;
    b.fixed = fixed;
    const auto of = [&](double p, double q) { return kg / 12.0 * (p * p + q * q); };
    b.inertia = {of(size.y, size.z), of(size.x, size.z), of(size.x, size.y), 0.0, 0.0, 0.0};
    b.size = std::max({size.x, size.y, size.z});
    std::vector<Vec3> corners;
    for (int i = 0; i < 8; ++i) {
        corners.push_back({(i & 1 ? 0.5 : -0.5) * size.x, (i & 2 ? 0.5 : -0.5) * size.y, (i & 4 ? 0.5 : -0.5) * size.z});
    }
    b.pieces = {corners};
    return b;
}

/// A joint at a point of the model, around or along `axis`
Hold Joined(const Scene& scene, ConstraintKind kind, int a, int b, Vec3 point, Vec3 axis, std::optional<Range> limits = {}) {
    PartConstraint c;
    c.kind = kind;
    c.a = a;
    c.b = b;
    const auto datum = [&](int body) {
        Datum d;
        d.form = kind == ConstraintKind::Ball ? Datum::Form::Point : Datum::Form::Axis;
        const auto& o = scene.bodies[static_cast<std::size_t>(body)].place.origin; // Not turned in these tests
        d.point = {point.x - o.x, point.y - o.y, point.z - o.z};
        d.direction = axis;
        d.xDir = std::abs(axis.x) > 0.5 ? Vec3{0.0, 1.0, 0.0} : Vec3{1.0, 0.0, 0.0};
        return d;
    };
    c.first = datum(a);
    c.second = datum(b);
    (kind == ConstraintKind::Slider ? c.slideLimits : c.turnLimits) = limits;
    return HoldOf(c, scene.bodies, {}).value();
}

std::unique_ptr<IMotionEngine> Start(const Scene& scene) {
    auto made = MakeMotionEngine(scene);
    EXPECT_TRUE(made) << made.error;
    return std::move(made.value);
}
void Go(IMotionEngine& engine, double seconds) {
    const auto done = engine.Advance(seconds);
    ASSERT_TRUE(done) << done.error;
}

/// A bar of 200 mm that hangs from its end at the origin
Scene HangingBar(double angleDeg) {
    Scene scene;
    scene.bodies = {Block({}, {10, 10, 10}, 1.0, true)};
    const double a = angleDeg / 180.0 * std::numbers::pi;
    Body bar = Block({100.0 * std::sin(a), 0.0, -100.0 * std::cos(a)}, {200, 10, 10}, 0.5);
    bar.place.xDir = {std::sin(a), 0.0, -std::cos(a)};
    bar.place.normal = {std::cos(a), 0.0, std::sin(a)};
    scene.bodies.push_back(bar);
    PartConstraint c;
    c.kind = ConstraintKind::Rotational;
    c.a = 0;
    c.b = 1;
    c.first.direction = {0.0, 1.0, 0.0};
    c.second.point = {-100.0, 0.0, 0.0};
    c.second.direction = {0.0, 1.0, 0.0};
    scene.holds = {HoldOf(c, scene.bodies, {}).value()};
    return scene;
}

} // namespace

TEST(MotionEngineTest, ABlockFallsAsFarAsItShould) {
    Scene scene;
    scene.bodies = {Block({0, 0, 500}, {40, 40, 40}, 2.0)};
    const auto engine = Start(scene);
    EXPECT_EQ(engine->Freedom(), 6);
    Go(*engine, 0.5);
    const auto now = engine->Now();
    EXPECT_NEAR(now.bodies[0].place.origin.z, 500.0 - 0.5 * kG * 0.25, 1.5);
    EXPECT_NEAR(now.bodies[0].velocity.z, -kG * 0.5, 1.0);
    EXPECT_NEAR(now.bodies[0].acceleration.z, -kG, 1.0);
}

TEST(MotionEngineTest, APendulumSwingsInItsTime) {
    const auto engine = Start(HangingBar(5.0));
    EXPECT_EQ(engine->Freedom(), 1);
    // A bar on its end: 2 pi sqrt(2 L / 3 g), and a little longer for 5 degrees
    const double wanted = 2.0 * std::numbers::pi * std::sqrt((200.0 * 200.0 / 3.0 + 100.0 / 12.0) / (kG * 100.0)) * (1.0 + std::pow(5.0 / 57.2958, 2) / 16.0);
    std::vector<double> crossings;
    double before = engine->Now().bodies[1].center.x;
    for (int i = 1; i < 2000 && crossings.size() < 5; ++i) {
        Go(*engine, 0.001);
        const double x = engine->Now().bodies[1].center.x;
        if (before > 0.0 && x <= 0.0) {
            crossings.push_back(0.001 * (i - x / (x - before)));
        }
        before = x;
    }
    ASSERT_GE(crossings.size(), 2u);
    EXPECT_NEAR(crossings[1] - crossings[0], wanted, 0.002 * wanted);
}

TEST(MotionEngineTest, AWeightOnASpringSwings) {
    Scene scene;
    scene.gravity = {};
    scene.bodies = {Block({}, {10, 10, 10}, 1.0, true), Block({0, 0, -110}, {20, 20, 20}, 2.0)};
    scene.springs = {{0, 1, {0, 0, 0}, {0, 0, -110}, 0.8, 0.0, 100.0}};
    const auto engine = Start(scene);
    const double period = 2.0 * std::numbers::pi * std::sqrt(2.0 / 800.0);
    EXPECT_NEAR(engine->Now().bodies[1].center.z, -110.0, 1e-6);
    Go(*engine, 0.5 * period);
    EXPECT_NEAR(engine->Now().bodies[1].center.z, -90.0, 0.2);
    EXPECT_NEAR(engine->Now().springs[0], -8.0, 0.1) << "it is pressed together";
    Go(*engine, 0.5 * period);
    EXPECT_NEAR(engine->Now().bodies[1].center.z, -110.0, 0.2);
}

TEST(MotionEngineTest, AHangingBarPullsWithItsWeight) {
    const auto engine = Start(HangingBar(0.0));
    Go(*engine, 0.1);
    EXPECT_NEAR(engine->Now().holds[0].newton, 0.5 * 9.81, 0.01);
    EXPECT_NEAR(engine->Now().holds[0].newtonMeter, 0.0, 1e-4);
}

TEST(MotionEngineTest, ACantileverCarriesItsMoment) {
    Scene scene;
    scene.bodies = {Block({}, {10, 10, 10}, 1.0, true), Block({100, 0, 0}, {200, 10, 10}, 0.5)};
    scene.holds = {Joined(scene, ConstraintKind::Rigid, 0, 1, {0, 0, 0}, {0, 0, 1})};
    scene.pushes = {{1, {200, 0, 0}, {0, 0, -10}, false, 0.0, 0.0}};
    const auto engine = Start(scene);
    EXPECT_EQ(engine->Freedom(), 0);
    Go(*engine, 0.05);
    EXPECT_NEAR(engine->Now().holds[0].newton, 0.5 * 9.81 + 10.0, 0.01);
    EXPECT_NEAR(engine->Now().holds[0].newtonMeter, 0.5 * 9.81 * 0.1 + 10.0 * 0.2, 0.005);
}

TEST(MotionEngineTest, AFourBarLinkageStaysClosed) {
    // Crank 40, rocker 80 and coupler from (0,0,40) to (100,0,80): four hinges, three of whose ways repeat each other.
    Scene scene;
    const Vec3 y{0, 1, 0};
    scene.bodies = {Block({}, {10, 10, 10}, 1.0, true), Block({0, 0, 20}, {10, 10, 40}, 0.2), Block({50, 0, 60}, {108, 10, 10}, 0.3),
                    Block({100, 0, 40}, {10, 10, 80}, 0.3)};
    scene.holds = {Joined(scene, ConstraintKind::Rotational, 0, 1, {0, 0, 0}, y), Joined(scene, ConstraintKind::Rotational, 1, 2, {0, 0, 40}, y),
                   Joined(scene, ConstraintKind::Rotational, 2, 3, {100, 0, 80}, y), Joined(scene, ConstraintKind::Rotational, 0, 3, {100, 0, 0}, y)};
    scene.motors = {{0, false, Motor::Drive::Speed, 60.0}};
    const auto engine = Start(scene);
    EXPECT_EQ(engine->Freedom(), 1);
    double least = 1e9;
    double most = -1e9;
    for (int i = 0; i < 40; ++i) {
        Go(*engine, 0.05);
        const auto now = engine->Now();
        const auto at = [&](std::size_t body, Vec3 p) {
            const auto& f = now.bodies[body].place;
            return Vec3{f.origin.x + f.xDir.x * p.x + f.normal.x * p.z, 0.0, f.origin.z + f.xDir.z * p.x + f.normal.z * p.z};
        };
        const Vec3 a = at(2, {50, 0, 20});
        const Vec3 b = at(3, {0, 0, 40});
        ASSERT_LT(std::hypot(a.x - b.x, a.z - b.z), 0.01) << "at " << now.seconds;
        least = std::min(least, now.holds[3].turn);
        most = std::max(most, now.holds[3].turn);
    }
    EXPECT_NEAR(engine->Now().holds[0].turn, 2.0 * 360.0 - 0.5 * 0.05 * 360.0, 1.0);
    EXPECT_GT(most - least, 40.0);
    EXPECT_LT(most - least, 90.0) << "the rocker only swings";
}

TEST(MotionEngineTest, AJointStopsAtItsEnds) {
    Scene scene = HangingBar(90.0);
    scene.holds[0].turn = Range{-30.0, 30.0};
    const auto engine = Start(scene);
    double largest = 0.0;
    for (int i = 0; i < 200; ++i) {
        Go(*engine, 0.005);
        largest = std::max(largest, std::abs(engine->Now().holds[0].turn));
    }
    EXPECT_NEAR(largest, 30.0, 0.3);
    EXPECT_NEAR(std::abs(engine->Now().holds[0].turn), 30.0, 0.3) << "gravity keeps it there";
    engine->SetGravity({0.0, 0.0, kG});
    Go(*engine, 0.1);
    EXPECT_LT(std::abs(engine->Now().holds[0].turn), 25.0) << "a stop does not hold it back";
}

TEST(MotionEngineTest, ASlideStopsAtItsEnd) {
    Scene scene;
    scene.bodies = {Block({}, {10, 10, 10}, 1.0, true), Block({0, 0, 100}, {20, 20, 20}, 1.0)};
    scene.holds = {Joined(scene, ConstraintKind::Slider, 0, 1, {0, 0, 100}, {0, 0, 1}, Range{70.0, 200.0})};
    scene.holds[0].slide = Range{-30.0, 100.0};
    const auto engine = Start(scene);
    Go(*engine, 0.5);
    EXPECT_NEAR(engine->Now().bodies[1].center.z, 70.0, 0.1);
    EXPECT_NEAR(engine->Now().holds[0].newton, 9.81, 0.05);
}

TEST(MotionEngineTest, GearsTurnTogether) {
    Scene scene;
    scene.gravity = {};
    scene.bodies = {Block({}, {10, 10, 10}, 1.0, true), Block({0, 0, 0}, {40, 40, 10}, 0.3), Block({60, 0, 0}, {80, 80, 10}, 1.0)};
    scene.holds = {Joined(scene, ConstraintKind::Rotational, 0, 1, {0, 0, 0}, {0, 0, 1}), Joined(scene, ConstraintKind::Rotational, 0, 2, {60, 0, 0}, {0, 0, 1})};
    scene.coupled = {{2, 0, 1, false, 20.0, 40.0}};
    scene.motors = {{0, false, Motor::Drive::Position, 90.0, 0.0, 0.0, 1.0}};
    const auto engine = Start(scene);
    Go(*engine, 1.2);
    EXPECT_NEAR(engine->Now().holds[0].turn, 90.0, 0.2);
    EXPECT_NEAR(engine->Now().holds[1].turn, -45.0, 0.2);
}

TEST(MotionEngineTest, AMotorNeedsTheTorqueOfTheWeight) {
    Scene scene = HangingBar(90.0);
    scene.motors = {{0, false, Motor::Drive::Speed, 1.0}};
    const auto engine = Start(scene);
    Go(*engine, 0.1);
    EXPECT_NEAR(std::abs(engine->Now().motors[0].effort), 0.5 * 9.81 * 0.1, 0.005);
    scene.motors[0].most = 0.2; // Too weak: the bar falls.
    const auto weak = Start(scene);
    Go(*weak, 0.3);
    EXPECT_LT(weak->Now().bodies[1].center.z, -30.0);
}

TEST(MotionEngineTest, ABlockComesToRestOnTheFloor) {
    Scene scene;
    scene.bodies = {Block({0, 0, 60}, {40, 40, 40}, 1.0), Block({0, 0, 120}, {40, 40, 40}, 1.0)};
    scene.collides = true;
    scene.floor = Floor{};
    const auto engine = Start(scene);
    Go(*engine, 1.0);
    EXPECT_NEAR(engine->Now().bodies[0].center.z, 20.0, 0.5);
    EXPECT_NEAR(engine->Now().bodies[1].center.z, 60.0, 0.8) << "one lies on the other";
}

TEST(MotionEngineTest, PartsGoThroughEachOtherOnlyWithoutCollisions) {
    Scene scene;
    scene.bodies = {Block({0, 0, 0}, {40, 40, 40}, 1.0, true), Block({0, 0, 60}, {40, 40, 40}, 1.0)};
    auto engine = Start(scene);
    Go(*engine, 0.3);
    EXPECT_LT(engine->Now().bodies[1].center.z, -100.0);
    scene.contacts = {{0, 1}};
    engine = Start(scene);
    Go(*engine, 0.3);
    EXPECT_NEAR(engine->Now().bodies[1].center.z, 40.0, 0.5);
}

TEST(MotionEngineTest, APartFollowsThePointer) {
    Scene scene = HangingBar(0.0);
    const auto engine = Start(scene);
    engine->Grab(1, {0.0, 0.0, -200.0});
    engine->PullTo({300.0, 0.0, 0.0});
    Go(*engine, 1.5);
    EXPECT_NEAR(engine->Now().holds[0].turn, -90.0, 8.0);
    engine->Release();
    Go(*engine, 0.15);
    EXPECT_GT(engine->Now().holds[0].turn, -80.0);
}

TEST(MotionEngineTest, AMotorOnAHeldJointIsRefused) {
    Scene scene = HangingBar(0.0);
    scene.holds[0].held[5] = true;
    scene.motors = {{0, false, Motor::Drive::Speed, 60.0}};
    EXPECT_FALSE(MakeMotionEngine(scene));
}

/// A part that tumbles faster and faster needs short steps. With long ones it gets energy from nowhere, until the study breaks off.
TEST(MotionEngineTest, TwoLoosePartsOnASpringStayTogether) {
    Scene scene;
    const Body plate = Block({59.0, 85.0, 32.0}, {200, 120, 10}, 0.24);
    Body post = Block({36.0, 75.0, 48.0}, {80, 50, 60}, 0.15);
    post.inertia = {142.0, 168.0, 67.0, 0.0, 0.0, 0.0};
    scene.bodies = {plate, post};
    scene.springs = {{0, 1, {59.0, 85.0, 37.0}, {36.0, 75.0, 119.0}, 1.0, 0.0, {}}};
    scene.pushes = {{1, {36.0, 75.0, 119.0}, {0, 0, -10}, false, 0.0, 0.0}};
    const auto engine = Start(scene);
    for (int i = 0; i < 300; ++i) {
        Go(*engine, 1.0 / 60.0);
        const auto now = engine->Now();
        const Vec3 a = now.bodies[0].center;
        const Vec3 b = now.bodies[1].center;
        ASSERT_LT(std::hypot(a.x - b.x, a.y - b.y, a.z - b.z), 600.0) << now.seconds;
    }
}
