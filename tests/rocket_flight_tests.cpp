#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/recovery.hpp"
#include "spark3d/rocketry/landing_spread.hpp"
#include "spark3d/rocketry/rocket_flight.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::rocketry {
namespace {

RocketDesign SmallRocket(double finSpan = 0.04) {
    RocketDesign design;
    design.name = "test";
    BodySection nose;
    nose.length = 0.08;
    nose.aftRadius = 0.0125;
    nose.wallThickness = 0.0015;
    nose.density = 1050.0;
    nose.shape = NoseShape::Ogive;
    BodySection tube;
    tube.length = 0.3;
    tube.foreRadius = tube.aftRadius = 0.0125;
    tube.wallThickness = 0.0005;
    tube.density = 680.0;
    design.body = {nose, tube};
    FinSet fins;
    fins.count = 3;
    fins.thickness = 0.002;
    fins.density = 170.0;
    fins.outline = TrapezoidalFin(0.05, 0.03, 0.025, finSpan);
    fins.position = 0.33;
    design.fins = {fins};
    design.masses = {{"chute", 0.008, 0.1, 0.05, 0.01, 0.0}};
    design.mounts = {{0.385, 0.0182}};
    return design;
}

/// Thrust in a simple shape, 10 newton seconds.
Motor TestMotor() {
    Motor motor;
    motor.name = "C5";
    motor.diameter = 0.018;
    motor.length = 0.07;
    motor.propellantMass = 0.012;
    motor.totalMass = 0.024;
    motor.curve = {{0.0, 0.0}, {0.1, 14.0}, {0.3, 14.0}, {0.4, 4.8}, {1.8, 4.8}, {1.9, 0.0}};
    return motor;
}

RocketFlight Launch(const RocketDesign& design, const RocketLaunch& launch) {
    EXPECT_TRUE(design.Problems().empty());
    auto flight = FlyRocket(design, TestMotor(), launch);
    EXPECT_TRUE(flight) << flight.error;
    EXPECT_TRUE(flight.value.problem.empty()) << flight.value.problem;
    return flight.value;
}

double DragArea(double diameter, double coefficient) {
    return coefficient * std::numbers::pi / 4.0 * diameter * diameter;
}

TEST(RocketFlight, StraightUpMatchesTheQuickEstimate) {
    const auto design = SmallRocket();
    const auto quick = EstimateVerticalFlight(design, TestMotor());
    const auto flight = Launch(design, {});
    EXPECT_TRUE(flight.liftsOff);
    EXPECT_NEAR(flight.apogee, quick.apogee, 0.005 * quick.apogee);
    EXPECT_NEAR(flight.apogeeTime, quick.timeToApogee, 0.05);
    EXPECT_NEAR(flight.maxSpeed, quick.maxSpeed, 0.005 * quick.maxSpeed);
    EXPECT_NEAR(flight.railExitSpeed, quick.railExitSpeed, 0.1);
    // It may glide a little as it turns over at the top, but goes up straight.
    const auto top = flight::SampleAt(flight.record, flight.apogeeTime);
    EXPECT_LT(std::hypot(top.position.x, top.position.y), 1.0);
    EXPECT_LT(flight.LandingDistance(), 0.05 * flight.apogee);
}

TEST(RocketFlight, StagesDropOffAndTheTopFliesOn) {
    auto design = SmallRocket();
    BodySection tube;
    tube.length = 0.1;
    tube.foreRadius = tube.aftRadius = 0.0125;
    tube.wallThickness = 0.0005;
    tube.density = 680.0;
    tube.stage = 1;
    design.body.push_back(tube);
    auto fins = design.fins.front();
    fins.position = 0.42;
    fins.outline = TrapezoidalFin(0.06, 0.04, 0.03, 0.06);
    fins.stage = 1;
    design.fins.push_back(fins);
    design.mounts.push_back({0.485, 0.0182, 1, 1});
    ASSERT_TRUE(design.Problems().empty());
    MotorPlan plan(TestMotor());
    plan.boosters = {{TestMotor(), 0.2, 0.3}};

    const auto quick = EstimateVerticalFlight(design, plan);
    const auto calm = FlyRocket(design, plan, {});
    ASSERT_TRUE(calm) << calm.error;
    EXPECT_NEAR(calm.value.apogee, quick.apogee, 0.005 * quick.apogee);
    EXPECT_NEAR(calm.value.maxSpeed, quick.maxSpeed, 0.005 * quick.maxSpeed);
    ASSERT_EQ(calm.value.drops.size(), 2U);
    EXPECT_FALSE(calm.value.drops[0]);
    ASSERT_TRUE(calm.value.drops[1]);
    EXPECT_NEAR(calm.value.drops[1]->first, 2.1, 0.01);
    EXPECT_NEAR(calm.value.drops[1]->second, quick.stages[1].dropHeight, 1.0);
    // The drop takes weight away. The speed goes on falling by the drag and the weight, which is
    // 50 m/s² before the drop and 35 m/s² after it.
    const auto before = flight::SampleAt(calm.value.record, 2.06);
    const auto after = flight::SampleAt(calm.value.record, 2.14);
    EXPECT_NEAR(before.massKg - after.massKg, StageMass(design, 1).mass + 0.012, 1e-6);
    EXPECT_LT(before.velocity.z - after.velocity.z, 0.08 * 50.0);
    EXPECT_GT(before.velocity.z - after.velocity.z, 0.08 * 35.0);

    RocketLaunch launch;
    launch.windSpeed = 4.0;
    launch.parachutes = {{"Parachute", DragArea(0.3, 0.8)}};
    const auto windy = FlyRocket(design, plan, launch);
    ASSERT_TRUE(windy) << windy.error;
    EXPECT_TRUE(windy.value.problem.empty()) << windy.value.problem;
    EXPECT_LT(windy.value.maxAngleOfAttack, 25.0);
    EXPECT_GT(windy.value.apogee, 0.8 * calm.value.apogee);
    ASSERT_TRUE(windy.value.landingTime);
}

TEST(RocketFlight, SideBoostersDropOff) {
    auto design = SmallRocket();
    SideGroup group;
    group.name = "Boosters";
    group.position = 0.2;
    group.distance = 0.0225;
    BodySection tip;
    tip.length = 0.03;
    tip.aftRadius = 0.0095;
    tip.wallThickness = 0.001;
    tip.density = 900.0;
    BodySection tube;
    tube.length = 0.15;
    tube.foreRadius = tube.aftRadius = 0.0095;
    tube.wallThickness = 0.0005;
    tube.density = 680.0;
    group.design.body = {tip, tube};
    group.design.mounts = {{0.18, 0.0182}};
    design.sides = {group};
    ASSERT_TRUE(design.Problems().empty());
    MotorPlan plan(TestMotor());
    plan.sides = {{TestMotor(), 0.3, 0.0}};
    const auto quick = EstimateVerticalFlight(design, plan);
    const auto flight = FlyRocket(design, plan, {});
    ASSERT_TRUE(flight) << flight.error;
    EXPECT_NEAR(flight.value.apogee, quick.apogee, 0.005 * quick.apogee);
    ASSERT_EQ(flight.value.sideDrops.size(), 1U);
    ASSERT_TRUE(flight.value.sideDrops[0]);
    EXPECT_NEAR(flight.value.sideDrops[0]->first, quick.sides[0].times.drop, 0.01);
    EXPECT_NEAR(flight.value.sideDrops[0]->second, quick.sides[0].dropHeight, 1.0);
    const double drop = quick.sides[0].times.drop;
    const auto before = flight::SampleAt(flight.value.record, drop - 0.05);
    const auto after = flight::SampleAt(flight.value.record, drop + 0.05);
    const double empty = TestMotor().totalMass - TestMotor().propellantMass;
    EXPECT_NEAR(before.massKg - after.massKg, SideMass(design.sides[0]).mass + 2.0 * empty, 1e-6);

    design.sides[0].dropsOff = false;
    const auto pods = FlyRocket(design, plan, {});
    ASSERT_TRUE(pods) << pods.error;
    EXPECT_FALSE(pods.value.sideDrops[0]);
}

TEST(RocketFlight, ParachuteSetsTheLandingSpeedAndTheWindTheDrift) {
    const auto design = SmallRocket();
    RocketLaunch launch;
    launch.parachutes = {{"Parachute", DragArea(0.3, 0.8)}};
    launch.windSpeed = 3.0;
    launch.windFrom = 270.0; // From the west
    const auto flight = Launch(design, launch);
    const double landing = EmptyMass(design).mass + 0.012;
    ASSERT_TRUE(flight.landingTime);
    ASSERT_TRUE(flight.HaveAllOpened());
    EXPECT_NEAR(flight.openings[0]->time, flight.apogeeTime, 0.01);
    const double down = DescentSpeed(landing, 0.3, 0.8);
    EXPECT_NEAR(flight.landingSpeed, std::hypot(down, 3.0), 0.1);
    // It turns into the wind on the way up, and then drifts with it.
    const auto top = flight::SampleAt(flight.record, flight.apogeeTime);
    EXPECT_GT(top.position.y, 2.0) << "west of the pad";
    EXPECT_NEAR(flight.landingEast, -top.position.y + 3.0 * (*flight.landingTime - flight.apogeeTime),
                0.1 * flight.LandingDistance());
    EXPECT_NEAR(flight.landingNorth, 0.0, 1.0);
}

TEST(RocketFlight, TiltedRailSendsItThatWay) {
    RocketLaunch launch;
    launch.railTilt = 10.0;
    launch.railDirection = 90.0; // East
    const auto flight = Launch(SmallRocket(), launch);
    EXPECT_GT(flight.landingEast, 30.0);
    EXPECT_NEAR(flight.landingNorth, 0.0, 1.0);
    const auto straight = Launch(SmallRocket(), {});
    EXPECT_LT(flight.apogee, straight.apogee);
    // Falls nose first, faster than under a parachute.
    EXPECT_GT(flight.landingSpeed, 20.0);
}

TEST(RocketFlight, UnstableRocketTumbles) {
    auto design = SmallRocket(0.006);
    const RocketAerodynamics air(design);
    auto loaded = EmptyMass(design);
    loaded.Add(CylinderMass(0.024, 0.315, 0.07, 0.009));
    ASSERT_LT(StabilityMargin(air, loaded.centerOfGravity), 0.0);
    RocketLaunch launch;
    launch.windSpeed = 2.0;
    const auto tumbling = Launch(design, launch);
    const auto stable = Launch(SmallRocket(), launch);
    EXPECT_GT(tumbling.maxAngleOfAttack, 60.0);
    EXPECT_LT(stable.maxAngleOfAttack, 15.0);
    EXPECT_LT(tumbling.apogee, 0.6 * stable.apogee);
}

TEST(RocketFlight, FastRocketDoesNotSwingUp) {
    auto design = SmallRocket(0.025);
    design.masses[0].mass = 0.03;
    Motor strong = TestMotor();
    strong.propellantMass = 0.025;
    strong.totalMass = 0.045;
    for (auto& point : strong.curve) {
        point.thrust *= 6.0;
    }
    RocketLaunch launch;
    launch.windSpeed = 3.0;
    const auto flight = FlyRocket(design, strong, launch);
    ASSERT_TRUE(flight) << flight.error;
    EXPECT_GT(flight.value.maxMach, 1.0);
    // The wind tilts it as it leaves the rail, and never again as much.
    for (const auto& sample : flight.value.record) {
        if (sample.time > 1.0 && sample.time < flight.value.burnoutTime + 1.0) {
            EXPECT_LT(std::hypot(sample.turnRate.y, sample.turnRate.z), 0.2) << sample.time;
        }
    }
}

TEST(RocketFlight, EjectionFollowsTheDelayOfTheMotor) {
    RocketLaunch launch;
    launch.parachutes = {{"Parachute", DragArea(0.3, 0.8)}};
    launch.ejectionDelay = 1.0;
    const auto early = Launch(SmallRocket(), launch);
    ASSERT_TRUE(early.HaveAllOpened());
    EXPECT_NEAR(early.openings[0]->time, TestMotor().BurnTime() + 1.0, 0.01);
    EXPECT_GT(early.openings[0]->speed, 20.0);
    EXPECT_LT(early.apogee, Launch(SmallRocket(), {}).apogee);
}

TEST(RocketFlight, SmallParachuteAtTheTopAndLargeOneLower) {
    const auto design = SmallRocket();
    const double weight = EmptyMass(design).mass + 0.012;
    RocketLaunch launch;
    launch.windSpeed = 4.0;
    launch.windFrom = 270.0;
    launch.ejectionDelay = 20.0; // Counts only for those that wait for the charge.
    launch.parachutes = {{"Main", DragArea(0.4, 0.8), ParachuteOpening::Height, 40.0},
                         {"Drogue", DragArea(0.1, 0.8), ParachuteOpening::Top}};
    const auto flight = Launch(design, launch);
    ASSERT_GT(flight.apogee, 80.0);
    ASSERT_TRUE(flight.HaveAllOpened());
    const auto& main = *flight.openings[0];
    const auto& drogue = *flight.openings[1];
    EXPECT_NEAR(drogue.time, flight.apogeeTime, 0.01);
    EXPECT_NEAR(drogue.height, flight.apogee, 0.1);
    EXPECT_NEAR(main.height, 40.0, 0.1);
    const double underDrogue = DescentSpeed(weight, 0.1, 0.8);
    EXPECT_NEAR(main.speed, underDrogue, 0.03 * underDrogue);
    // The small one stays open beside the large one.
    const double atLast = DescentSpeed(weight, std::hypot(0.4, 0.1), 0.8);
    EXPECT_NEAR(flight.landingSpeed, std::hypot(atLast, 4.0), 0.1);

    // The large one alone from the top on lets the wind carry the rocket much farther.
    launch.parachutes = {{"Main", DragArea(0.4, 0.8), ParachuteOpening::Top}};
    const auto slow = Launch(design, launch);
    EXPECT_GT(*slow.landingTime, 1.5 * *flight.landingTime);
    EXPECT_GT(slow.landingEast, flight.landingEast + 30.0);
}

TEST(RocketFlight, ParachuteOpensAtTheTopBelowItsHeightAndLaterWithADelay) {
    RocketLaunch launch;
    launch.parachutes = {{"Main", DragArea(0.3, 0.8), ParachuteOpening::Height, 5000.0}};
    const auto low = Launch(SmallRocket(), launch);
    ASSERT_TRUE(low.HaveAllOpened());
    EXPECT_NEAR(low.openings[0]->time, low.apogeeTime, 0.01);

    launch.parachutes = {{"First", DragArea(0.1, 0.8), ParachuteOpening::Top, 0.0, 1.5},
                         {"Never", DragArea(0.3, 0.8), ParachuteOpening::Height, 20.0, 500.0}};
    const auto late = Launch(SmallRocket(), launch);
    ASSERT_TRUE(late.openings[0]);
    EXPECT_NEAR(late.openings[0]->time, late.apogeeTime + 1.5, 0.01);
    EXPECT_FALSE(late.openings[1]);
    EXPECT_FALSE(late.HaveAllOpened());
    EXPECT_FALSE(Launch(SmallRocket(), {}).HaveAllOpened());

    launch.parachutes[0].delay = -1.0;
    EXPECT_FALSE(FlyRocket(SmallRocket(), TestMotor(), launch));
}

TEST(RocketFlight, RecordRunsFromIgnitionToTheGround) {
    const auto flight = Launch(SmallRocket(), {});
    ASSERT_GT(flight.record.size(), 100U);
    EXPECT_DOUBLE_EQ(flight.record.front().time, 0.0);
    EXPECT_NEAR(flight.record.back().time, *flight.landingTime, 1e-9);
    EXPECT_TRUE(std::ranges::is_sorted(flight.record, {}, &flight::FlightSample::time));
    for (std::size_t i = 1; i < flight.record.size(); ++i) {
        const auto& a = flight.record[i - 1];
        const auto& b = flight.record[i];
        EXPECT_LT(std::abs(b.position.z - a.position.z), 5.0) << b.time;
    }
    // The nose points up at the start.
    const auto nose = flight::Rotate(flight.record.front().attitude, {1.0, 0.0, 0.0});
    EXPECT_NEAR(nose.z, 1.0, 1e-6);
}

TEST(LandingSpread, WithoutDifferencesEveryLaunchIsTheSame) {
    const auto design = SmallRocket();
    RocketLaunch launch;
    launch.windSpeed = 4.0;
    launch.windFrom = 270.0;
    launch.parachutes = {{"Parachute", DragArea(0.3, 0.8)}};
    LaunchSpread none{0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    const auto spread = SpreadLandings(design, TestMotor(), launch, none, 2);
    ASSERT_TRUE(spread) << spread.error;
    ASSERT_EQ(spread.value.points.size(), 2U);
    const auto one = Launch(design, launch);
    for (const auto& point : spread.value.points) {
        EXPECT_NEAR(point.north, one.landingNorth, 0.1);
        EXPECT_NEAR(point.east, one.landingEast, 0.1);
        EXPECT_NEAR(point.apogee, one.apogee, 0.01);
        EXPECT_TRUE(point.hasOpened);
    }
}

TEST(LandingSpread, DifferencesSpreadTheLandings) {
    const auto design = SmallRocket();
    RocketLaunch launch;
    launch.windSpeed = 4.0;
    launch.windFrom = 270.0;
    launch.parachutes = {{"Parachute", DragArea(0.3, 0.8)}};
    int heard = 0;
    const auto spread = SpreadLandings(design, TestMotor(), launch, {}, 12, 7, [&heard](int done) { heard = done; });
    ASSERT_TRUE(spread) << spread.error;
    EXPECT_EQ(heard, 12);
    EXPECT_EQ(spread.value.failed, 0);
    double east = 0.0;
    for (const auto& point : spread.value.points) {
        east += point.east / 12.0;
    }
    EXPECT_NEAR(east, Launch(design, launch).landingEast, 0.35 * Launch(design, launch).landingEast);
    EXPECT_LT(spread.value.DistanceOf(0.1), 0.95 * spread.value.DistanceOf(1.0));
    EXPECT_LT(spread.value.LowestApogee(), 0.99 * spread.value.HighestApogee());
    // The same seed gives the same launches.
    const auto again = SpreadLandings(design, TestMotor(), launch, {}, 1, 7);
    EXPECT_NEAR(again.value.points.front().east, spread.value.points.front().east, 0.1);
}

TEST(LandingSpread, ShareOfTheLandingsIsCounted) {
    LandingSpread spread;
    EXPECT_EQ(spread.DistanceOf(0.9), 0.0);
    for (int i = 1; i <= 10; ++i) {
        spread.points.push_back({0.0, -10.0 * i, 100.0 + i, 5.0, true});
    }
    EXPECT_DOUBLE_EQ(spread.DistanceOf(0.9), 90.0);
    EXPECT_DOUBLE_EQ(spread.DistanceOf(1.0), 100.0);
    EXPECT_DOUBLE_EQ(spread.DistanceOf(0.0), 10.0);
    EXPECT_DOUBLE_EQ(spread.HighestApogee(), 110.0);
}

TEST(LandingSpread, CancelStopsItAndBadSettingsAreRefused) {
    const auto design = SmallRocket();
    std::atomic<bool> cancel = false;
    int heard = 0;
    const auto stopped = SpreadLandings(design, TestMotor(), {}, {}, 50, 1,
                                        [&](int done) {
                                            heard = done;
                                            cancel = true;
                                        },
                                        &cancel);
    EXPECT_FALSE(stopped);
    EXPECT_TRUE(stopped.error.empty());
    EXPECT_EQ(heard, 1);
    LaunchSpread wrong;
    wrong.drag = -0.1;
    EXPECT_FALSE(SpreadLandings(design, TestMotor(), {}, wrong, 5));
    EXPECT_FALSE(SpreadLandings(design, TestMotor(), {}, {}, 0));
    auto weak = TestMotor();
    for (auto& point : weak.curve) {
        point.thrust *= 0.01;
    }
    const auto stays = SpreadLandings(design, weak, {}, {}, 2);
    EXPECT_FALSE(stays);
    EXPECT_FALSE(stays.error.empty());
}

TEST(RocketFlight, WeakMotorStaysOnThePadAndBadSettingsAreRefused) {
    auto design = SmallRocket();
    design.masses[0].mass = 5.0;
    const auto heavy = FlyRocket(design, TestMotor(), {});
    ASSERT_TRUE(heavy);
    EXPECT_FALSE(heavy.value.liftsOff);
    RocketLaunch flat;
    flat.railTilt = 85.0;
    EXPECT_FALSE(FlyRocket(SmallRocket(), TestMotor(), flat));
}

} // namespace
} // namespace spark3d::rocketry
