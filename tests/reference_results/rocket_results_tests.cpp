#include "reference_results.hpp"

#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/atmosphere.hpp"
#include "spark3d/rocketry/flutter.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/recovery.hpp"
#include "spark3d/rocketry/vertical_flight.hpp"
#ifdef SPARK3D_REFERENCE_FLIGHTS
#include "spark3d/rocketry/rocket_flight.hpp"
#endif

#include <gtest/gtest.h>

#include <cstddef>
#include <numbers>
#include <string>

namespace {

using namespace spark3d::rocketry;
using spark3d::tests::ReferenceResults;

BodySection Tube(double length, double radius, int stage = 0) {
    BodySection tube;
    tube.length = length;
    tube.foreRadius = tube.aftRadius = radius;
    tube.wallThickness = 0.0005;
    tube.density = 680.0;
    tube.stage = stage;
    return tube;
}

FinSet Fins(double position, double span, int stage = 0) {
    FinSet fins;
    fins.count = 3;
    fins.thickness = 0.002;
    fins.density = 170.0;
    fins.outline = TrapezoidalFin(0.05, 0.03, 0.025, span);
    fins.position = position;
    fins.stage = stage;
    return fins;
}

RocketDesign OneStage() {
    RocketDesign design;
    design.name = "reference";
    BodySection nose;
    nose.length = 0.08;
    nose.aftRadius = 0.0125;
    nose.wallThickness = 0.0015;
    nose.density = 1050.0;
    nose.shape = NoseShape::Ogive;
    design.body = {nose, Tube(0.3, 0.0125)};
    design.fins = {Fins(0.33, 0.04)};
    design.masses = {{"chute", 0.008, 0.1, 0.05, 0.01, 0.0}};
    design.mounts = {{0.385, 0.0182}};
    return design;
}

RocketDesign TwoStages() {
    auto design = OneStage();
    design.body.push_back(Tube(0.1, 0.0125, 1));
    design.fins.push_back(Fins(0.43, 0.06, 1));
    design.mounts.push_back({0.485, 0.0182, 1, 1});
    return design;
}

/// 10 newton seconds
Motor SmallMotor() {
    Motor motor;
    motor.name = "C5";
    motor.diameter = 0.018;
    motor.length = 0.07;
    motor.propellantMass = 0.012;
    motor.totalMass = 0.024;
    motor.curve = {{0.0, 0.0}, {0.1, 14.0}, {0.3, 14.0}, {0.4, 4.8}, {1.8, 4.8}, {1.9, 0.0}};
    return motor;
}

MotorPlan TwoMotors() {
    MotorPlan plan(SmallMotor());
    plan.boosters = {{SmallMotor(), 0.2, 0.3}};
    return plan;
}

TEST(ReferenceResultsTest, AirAtDifferentHeights) {
    ReferenceResults saved("rocket_air");
    for (const int height : {0, 1000, 5000, 11000, 15000, 25000, 40000, 60000, 80000}) {
        const Air air = StandardAir(height);
        const std::string at = " at " + std::to_string(height) + " m";
        saved.Check("density" + at, air.density, 0.0);
        saved.Check("pressure" + at, air.pressure, 0.0);
        saved.Check("speed of sound" + at, air.soundSpeed, 0.0);
    }
}

TEST(ReferenceResultsTest, RocketMassAndAerodynamics) {
    ReferenceResults saved("rocket_aerodynamics");
    const auto design = TwoStages();
    ASSERT_TRUE(design.Problems().empty());
    const auto mass = EmptyMass(design);
    saved.Check("mass", mass.mass);
    saved.Check("center of gravity", mass.centerOfGravity);
    saved.Check("roll inertia", mass.rollInertia, 0.0);
    saved.Check("pitch inertia", mass.pitchInertia, 0.0);
    const RocketAerodynamics shape(design);
    const Air air = StandardAir(0.0);
    for (const double mach : {0.1, 0.5, 0.9, 1.1, 2.0}) {
        const std::string at = " at Mach " + std::to_string(mach).substr(0, 3);
        const auto drag = shape.Drag(mach * air.soundSpeed, air);
        saved.Check("friction" + at, drag.friction);
        saved.Check("pressure drag" + at, drag.pressure);
        saved.Check("base drag" + at, drag.base);
        const auto normal = shape.Normal(mach, 0.05);
        saved.Check("lift slope" + at, normal.slope);
        saved.Check("center of pressure" + at, normal.centerOfPressure);
        saved.Check("turn damping" + at, shape.TurnDamping(mach, mass.centerOfGravity));
    }
}

TEST(ReferenceResultsTest, RocketStraightUp) {
    ReferenceResults saved("rocket_straight_up", ReferenceResults::kSimulated);
    const auto check = [&](const std::string& name, const RocketDesign& design, const MotorPlan& plan, const LaunchConditions& site) {
        const auto flight = EstimateVerticalFlight(design, plan, site);
        saved.Check(name + ": height", flight.apogee);
        saved.Check(name + ": time to the top", flight.timeToApogee);
        saved.Check(name + ": speed", flight.maxSpeed);
        saved.Check(name + ": acceleration", flight.maxAcceleration);
        saved.Check(name + ": speed at the end of the rail", flight.railExitSpeed);
        saved.Check(name + ": margin", flight.marginAtLaunch);
        const auto fins = CheckFins(design, plan, flight, site);
        for (std::size_t i = 0; i < fins.size(); ++i) {
            saved.Check(name + ": flutter share of fins " + std::to_string(i + 1), fins[i].share);
        }
    };
    check("one stage", OneStage(), SmallMotor(), {});
    check("one stage in the mountains", OneStage(), SmallMotor(), {1.5, 2000.0, 300.0, 100500.0});
    check("two stages", TwoStages(), TwoMotors(), {});
    saved.Check("sinking speed", DescentSpeed(0.05, 0.3, 0.8));
}

#ifdef SPARK3D_REFERENCE_FLIGHTS
void CheckFlight(ReferenceResults& saved, const std::string& name, const RocketDesign& design, const MotorPlan& plan, const RocketLaunch& launch) {
    const auto flown = FlyRocket(design, plan, launch);
    ASSERT_TRUE(flown) << flown.error;
    EXPECT_EQ(flown.value.problem, "");
    ASSERT_TRUE(flown.value.landingTime);
    saved.Check(name + ": height", flown.value.apogee);
    saved.Check(name + ": time to the top", flown.value.apogeeTime);
    saved.Check(name + ": speed", flown.value.maxSpeed);
    saved.Check(name + ": largest angle to the air", flown.value.maxAngleOfAttack, 1.0e-4);
    saved.Check(name + ": landing time", *flown.value.landingTime);
    saved.Check(name + ": landing speed", flown.value.landingSpeed);
    saved.Check(name + ": landing north", flown.value.landingNorth, 1.0e-3);
    saved.Check(name + ": landing east", flown.value.landingEast, 1.0e-3);
}

TEST(ReferenceResultsTest, RocketInWindWithAParachute) {
    ReferenceResults saved("rocket_flight", 1.0e-4);
    RocketLaunch launch;
    launch.railTilt = 5.0;
    launch.railDirection = 30.0;
    launch.windSpeed = 3.0;
    launch.windFrom = 250.0;
    Parachute chute;
    chute.name = "Parachute";
    chute.dragArea = 0.8 * std::numbers::pi / 4.0 * 0.3 * 0.3;
    launch.parachutes = {chute};
    CheckFlight(saved, "one stage", OneStage(), SmallMotor(), launch);
    CheckFlight(saved, "two stages", TwoStages(), TwoMotors(), launch);
}
#endif

} // namespace
