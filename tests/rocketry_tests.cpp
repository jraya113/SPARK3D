#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/atmosphere.hpp"
#include "spark3d/rocketry/flutter.hpp"
#include "spark3d/rocketry/tubes.hpp"
#include "spark3d/rocketry/materials.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/vertical_flight.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d::rocketry;

struct ReferencePoint {
    double mach;
    double tilt;
    double slope;
    double centerOfPressure;
    double friction;
    double pressure;
    double base;
};

struct Reference {
    std::string rocket;
    double mass;
    double centerOfGravity;
    double rollInertia;
    double pitchInertia;
    std::vector<ReferencePoint> points;
};

// The same eight rockets calculated by OpenRocket 24.12, without a motor.
const std::vector<Reference>& References() {
    static const std::vector<Reference> references{
        // clang-format off
    {"small", 0.022535612, 0.149918, 2.67150e-06, 0.000188591, {
         {0.10, 0.0, 15.4756, 0.302877, 0.432558, 0.0622573, 0.121300},
         {0.30, 0.0, 15.6280, 0.303255, 0.429094, 0.0727145, 0.131700},
         {0.70, 0.0, 16.5015, 0.306224, 0.411775, 0.155343, 0.183700},
         {0.95, 0.0, 17.6636, 0.311022, 0.387327, 0.313202, 0.237325},
         {1.05, 0.0, 18.0402, 0.312698, 0.366144, 0.356463, 0.238095},
         {1.20, 0.0, 17.4149, 0.312712, 0.343862, 0.348863, 0.208333},
         {1.70, 0.0, 10.4774, 0.291238, 0.284825, 0.335686, 0.147059},
         {2.50, 0.0, 7.08641, 0.263621, 0.203761, 0.348574, 0.100000},
         {0.30, 0.1, 17.6034, 0.291612, 0.429094, 0.0727145, 0.131700},
     }},
    {"large", 1.1657757, 0.817575, 0.00231378, 0.230141, {
         {0.10, 0.0, 12.0239, 1.083424, 0.389576, 0.108087, 0.0725428},
         {0.30, 0.0, 12.1033, 1.084723, 0.386456, 0.111994, 0.0787625},
         {0.70, 0.0, 12.5368, 1.094199, 0.370857, 0.131919, 0.109861},
         {0.95, 0.0, 13.0637, 1.108763, 0.348839, 0.157871, 0.141931},
         {1.05, 0.0, 13.3297, 1.115216, 0.329761, 0.192686, 0.142392},
         {1.20, 0.0, 13.5696, 1.122079, 0.309693, 0.212264, 0.124593},
         {1.70, 0.0, 9.88390, 1.062438, 0.256523, 0.224596, 0.0879477},
         {2.50, 0.0, 6.40878, 0.933238, 0.183513, 0.217506, 0.0598044},
         {0.30, 0.1, 14.6112, 1.032043, 0.386456, 0.111994, 0.0787625},
     }},
    {"shoulder", 0.039334384, 0.351075, 2.22496e-05, 0.00154692, {
         {0.10, 0.0, 18.2279, 0.538657, 0.374586, 0.0175421, 0.121300},
         {0.30, 0.0, 18.3723, 0.539006, 0.371586, 0.0271966, 0.131700},
         {0.70, 0.0, 19.1763, 0.542382, 0.356588, 0.106424, 0.183700},
         {0.95, 0.0, 20.1827, 0.548410, 0.335417, 0.334676, 0.237325},
         {1.05, 0.0, 20.5098, 0.550626, 0.317072, 0.424375, 0.238095},
         {1.20, 0.0, 19.9950, 0.551615, 0.297777, 0.421295, 0.208333},
         {1.70, 0.0, 12.7287, 0.531099, 0.246652, 0.378338, 0.147059},
         {2.50, 0.0, 8.43722, 0.498803, 0.176452, 0.379846, 0.100000},
         {0.30, 0.1, 20.0453, 0.525333, 0.371586, 0.0271966, 0.131700},
     }},
    {"Ellipsoid", 0.046803694, 0.232128, 1.52260e-05, 0.00164076, {
         {0.10, 0.0, 2.00000, 0.050007, 0.313252, 1.85197e-06, 0.121300},
         {0.30, 0.0, 2.00000, 0.050007, 0.310744, 0.000186470, 0.131700},
         {0.70, 0.0, 2.00000, 0.050007, 0.298201, 0.00767981, 0.183700},
         {0.95, 0.0, 2.00000, 0.050007, 0.280497, 0.0293501, 0.237325},
         {1.05, 0.0, 2.00000, 0.050007, 0.265156, 0.0455447, 0.238095},
         {1.20, 0.0, 2.00000, 0.050007, 0.249020, 0.0818543, 0.208333},
         {1.70, 0.0, 2.00000, 0.050007, 0.206266, 0.117405, 0.147059},
         {2.50, 0.0, 2.00000, 0.050007, 0.147560, 0.123392, 0.100000},
         {0.30, 0.1, 4.15257, 0.200670, 0.310744, 0.000186470, 0.131700},
     }},
    {"Power series", 0.041331682, 0.254632, 1.24890e-05, 0.00145351, {
         {0.10, 0.0, 2.00000, 0.081820, 0.300901, 0.00000, 0.121300},
         {0.30, 0.0, 2.00000, 0.081820, 0.298492, 0.00000, 0.131700},
         {0.70, 0.0, 2.00000, 0.081820, 0.286444, 0.00000, 0.183700},
         {0.95, 0.0, 2.00000, 0.081820, 0.269437, 0.0171324, 0.237325},
         {1.05, 0.0, 2.00000, 0.081820, 0.254701, 0.0589461, 0.238095},
         {1.20, 0.0, 2.00000, 0.081820, 0.239201, 0.0674512, 0.208333},
         {1.70, 0.0, 2.00000, 0.081820, 0.198133, 0.0614019, 0.147059},
         {2.50, 0.0, 2.00000, 0.081820, 0.141742, 0.0549719, 0.100000},
         {0.30, 0.1, 4.06867, 0.219117, 0.298492, 0.00000, 0.131700},
     }},
    {"Parabolic series", 0.039556582, 0.264101, 1.21228e-05, 0.00136946, {
         {0.10, 0.0, 2.00000, 0.088368, 0.296847, 0.00000, 0.121300},
         {0.30, 0.0, 2.00000, 0.088368, 0.294470, 0.00000, 0.131700},
         {0.70, 0.0, 2.00000, 0.088368, 0.282584, 0.00000, 0.183700},
         {0.95, 0.0, 2.00000, 0.088368, 0.265807, 0.0224933, 0.237325},
         {1.05, 0.0, 2.00000, 0.088368, 0.251269, 0.0865932, 0.238095},
         {1.20, 0.0, 2.00000, 0.088368, 0.235978, 0.0817707, 0.208333},
         {1.70, 0.0, 2.00000, 0.088368, 0.195464, 0.0610825, 0.147059},
         {2.50, 0.0, 2.00000, 0.088368, 0.139832, 0.0606514, 0.100000},
         {0.30, 0.1, 4.04066, 0.223570, 0.294470, 0.00000, 0.131700},
     }},
    {"Haack series", 0.043903370, 0.244306, 1.39441e-05, 0.00153206, {
         {0.10, 0.0, 2.00000, 0.065637, 0.306666, 0.00000, 0.121300},
         {0.30, 0.0, 2.00000, 0.065637, 0.304210, 0.00000, 0.131700},
         {0.70, 0.0, 2.00000, 0.065637, 0.291931, 0.00000, 0.183700},
         {0.95, 0.0, 2.00000, 0.065637, 0.274599, 0.00561024, 0.237325},
         {1.05, 0.0, 2.00000, 0.065637, 0.259581, 0.0464733, 0.238095},
         {1.20, 0.0, 2.00000, 0.065637, 0.243784, 0.0735233, 0.208333},
         {1.70, 0.0, 2.00000, 0.065637, 0.201929, 0.0855308, 0.147059},
         {2.50, 0.0, 2.00000, 0.065637, 0.144458, 0.0823181, 0.100000},
         {0.30, 0.1, 4.10805, 0.209914, 0.304210, 0.00000, 0.131700},
     }},
    {"Ogive", 0.039054580, 0.266535, 1.19226e-05, 0.00135058, {
         {0.10, 0.0, 2.00000, 0.090957, 0.295716, 0.00626047, 0.121300},
         {0.30, 0.0, 2.00000, 0.090957, 0.293348, 0.00626047, 0.131700},
         {0.70, 0.0, 2.00000, 0.090957, 0.281508, 0.00640941, 0.183700},
         {0.95, 0.0, 2.00000, 0.090957, 0.264794, 0.0338354, 0.237325},
         {1.05, 0.0, 2.00000, 0.090957, 0.250312, 0.116651, 0.238095},
         {1.20, 0.0, 2.00000, 0.090957, 0.235080, 0.0938135, 0.208333},
         {1.70, 0.0, 2.00000, 0.090957, 0.194719, 0.0398579, 0.147059},
         {2.50, 0.0, 2.00000, 0.090957, 0.139300, 0.0293050, 0.100000},
         {0.30, 0.1, 4.03286, 0.225138, 0.293348, 0.00626047, 0.131700},
     }},
        // clang-format on
    };
    return references;
}

/// The air that OpenRocket used for the numbers above.
Air ReferenceAir() {
    Air air;
    air.temperature = 293.15;
    air.pressure = 101325.0;
    air.density = 1.204106;
    air.soundSpeed = 343.4189;
    air.kinematicViscosity = 1.52563e-5;
    return air;
}

RocketDesign SmallRocket() {
    RocketDesign d;
    d.name = "small";
    d.body = {{"Nose", 0.09, 0.0, 0.012, 0.002, 900.0, NoseShape::Ogive, 1.0},
              {"Tube", 0.28, 0.012, 0.012, 0.0004, 700.0}};
    d.fins = {{"Fins", 3, 0.32, 0.0016, 160.0, FinCrossSection::Rounded, TrapezoidalFin(0.05, 0.03, 0.025, 0.035)}};
    d.lugs = {{0.19, 0.04, 0.003, 0.002, 700.0}};
    d.masses = {{"Parachute", 0.008, 0.12, 0.05, 0.008}};
    d.mounts = {{0.37, 0.018}};
    return d;
}

RocketDesign NoseOnTube(NoseShape shape, double parameter) {
    RocketDesign d;
    d.body = {{"Nose", 0.15, 0.0, 0.02, 0.002, 900.0, shape, parameter},
              {"Tube", 0.5, 0.02, 0.02, 0.0005, 700.0}};
    return d;
}

std::map<std::string, RocketDesign> Rockets() {
    std::map<std::string, RocketDesign> rockets;
    rockets["small"] = SmallRocket();
    RocketDesign& large = rockets["large"];
    large.body = {{"Nose", 0.3, 0.0, 0.0375, 0.003, 1800.0, NoseShape::HaackSeries, 0.0},
                  {"Tube", 1.1, 0.0375, 0.0375, 0.0015, 1800.0},
                  {"Boattail", 0.06, 0.0375, 0.029, 0.002, 1200.0}};
    large.fins = {{"Fins", 4, 1.21, 0.003, 1800.0, FinCrossSection::Square, TrapezoidalFin(0.18, 0.07, 0.09, 0.08)}};
    RocketDesign& shoulder = rockets["shoulder"];
    shoulder.body = {{"Nose", 0.1, 0.0, 0.015, 0.002, 900.0},
                     {"Tube", 0.15, 0.015, 0.015, 0.0005, 700.0},
                     {"Shoulder", 0.05, 0.015, 0.022, 0.001, 900.0},
                     {"Tube", 0.35, 0.022, 0.022, 0.0005, 700.0}};
    shoulder.fins = {{"Fins", 6, 0.56, 0.002, 160.0, FinCrossSection::Airfoil, EllipticalFin(0.08, 0.05)}};
    rockets["Ellipsoid"] = NoseOnTube(NoseShape::Ellipsoid, 0.0);
    rockets["Power series"] = NoseOnTube(NoseShape::PowerSeries, 0.6);
    rockets["Parabolic series"] = NoseOnTube(NoseShape::ParabolicSeries, 0.6);
    rockets["Haack series"] = NoseOnTube(NoseShape::HaackSeries, 0.333);
    rockets["Ogive"] = NoseOnTube(NoseShape::Ogive, 0.5);
    return rockets;
}

Motor TestMotor() {
    Motor motor;
    motor.name = "T5";
    motor.diameter = 0.018;
    motor.length = 0.07;
    motor.propellantMass = 0.011;
    motor.totalMass = 0.024;
    motor.curve = {{0.0, 0.0}, {0.1, 5.0}, {0.2, 12.0}, {0.4, 5.0}, {1.4, 5.0}, {1.6, 0.0}};
    return motor;
}

TEST(RocketryTest, WeightAndBalanceMatchOpenRocket) {
    const auto rockets = Rockets();
    for (const Reference& r : References()) {
        SCOPED_TRACE(r.rocket);
        const RocketDesign& design = rockets.at(r.rocket);
        EXPECT_TRUE(design.Problems().empty());
        const MassProperties m = EmptyMass(design);
        EXPECT_NEAR(m.mass, r.mass, r.mass * 0.001);
        EXPECT_NEAR(m.centerOfGravity, r.centerOfGravity, 0.0001);
        EXPECT_NEAR(m.pitchInertia, r.pitchInertia, r.pitchInertia * 0.001);
        // OpenRocket simplifies the fins here.
        EXPECT_NEAR(m.rollInertia, r.rollInertia, r.rollInertia * 0.025);
    }
}

TEST(RocketryTest, StabilityMatchesOpenRocket) {
    const auto rockets = Rockets();
    for (const Reference& r : References()) {
        const RocketAerodynamics aerodynamics(rockets.at(r.rocket));
        for (const ReferencePoint& p : r.points) {
            SCOPED_TRACE(r.rocket + " at Mach " + std::to_string(p.mach));
            // Between Mach 0.9 and 1.5 OpenRocket takes the slope of its blend at the current
            // speed instead of at Mach 0.9, so the two differ slightly there.
            const bool blend = p.mach > 0.9 && p.mach < 1.5;
            const NormalForce n = aerodynamics.Normal(p.mach, p.tilt);
            EXPECT_NEAR(n.slope, p.slope, p.slope * (blend ? 0.02 : 0.002));
            EXPECT_NEAR(n.centerOfPressure, p.centerOfPressure, blend ? 0.0015 : 0.0002);
        }
    }
}

TEST(RocketryTest, DragMatchesOpenRocket) {
    const auto rockets = Rockets();
    const Air air = ReferenceAir();
    for (const Reference& r : References()) {
        const RocketAerodynamics aerodynamics(rockets.at(r.rocket));
        for (const ReferencePoint& p : r.points) {
            if (p.tilt != 0.0) {
                continue;
            }
            SCOPED_TRACE(r.rocket + " at Mach " + std::to_string(p.mach));
            const DragCoefficients drag = aerodynamics.Drag(p.mach * air.soundSpeed, air);
            EXPECT_NEAR(drag.friction, p.friction, p.friction * 0.001);
            EXPECT_NEAR(drag.pressure, p.pressure, 0.0002 + p.pressure * 0.005);
            EXPECT_NEAR(drag.base, p.base, p.base * 0.001);
        }
    }
}

TEST(RocketryTest, RailButtonsAddWeightAndDrag) {
    const Air air = ReferenceAir();
    const auto plain = SmallRocket();
    auto design = plain;
    spark3d::rocketry::RailButton button{0.2, 0.0047625, 0.003175, 0.00762, 0.00127, 0.003175, 1420.0};
    design.buttons = {button};
    button.position = 0.3;
    design.buttons.push_back(button);
    EXPECT_TRUE(design.Problems().empty());

    const auto before = spark3d::rocketry::EmptyMass(plain);
    const auto after = spark3d::rocketry::EmptyMass(design);
    EXPECT_NEAR(button.Volume(), 417.28e-9, 0.01e-9);
    EXPECT_NEAR(after.mass - before.mass, 2.0 * 1420.0 * button.Volume(), 1e-9);
    EXPECT_NEAR(after.mass * after.centerOfGravity - before.mass * before.centerOfGravity,
                (after.mass - before.mass) * 0.25, 1e-9);
    // By hand from the method of OpenRocket: layers of 4.90 and 6.78 mm, so the air passes at Mach
    // 0.1186 and 0.0970.
    const double drag = RocketAerodynamics(design).Drag(60.0, air).pressure - RocketAerodynamics(plain).Drag(60.0, air).pressure;
    EXPECT_NEAR(drag, 0.11018, 0.0002);

    design.buttons.front().rimThickness = 0.02;
    EXPECT_EQ(design.Problems().size(), 1U);
}

TEST(RocketryTest, HeightMatchesOpenRocket) {
    RocketDesign design = SmallRocket();
    design.masses.push_back({"Motor mount", 0.0008635924, 0.3, 0.07, 0.0095});
    const VerticalFlight flight = EstimateVerticalFlight(design, TestMotor());
    EXPECT_TRUE(flight.liftsOff);
    // OpenRocket 24.12, without wind: 357.441 m, 129.274 m/s, 249.67 m/s2 and 7.309 s.
    EXPECT_NEAR(flight.apogee, 357.441, 0.5);
    EXPECT_NEAR(flight.maxSpeed, 129.274, 0.3);
    EXPECT_NEAR(flight.maxAcceleration, 249.67, 0.5);
    EXPECT_NEAR(flight.timeToApogee, 7.309, 0.03);
    EXPECT_NEAR(flight.IdealDelay(), 5.7, 0.05);
    EXPECT_GT(flight.railExitSpeed, 15.0);
    EXPECT_LT(flight.railExitSpeed, 20.0);
    EXPECT_GT(flight.marginAtLaunch, 1.0);
}

/// The small rocket on a booster with its own fins and motor.
RocketDesign TwoStages() {
    RocketDesign d = SmallRocket();
    d.masses.push_back({"Motor mount", 0.0008635924, 0.3, 0.07, 0.0095});
    d.body.push_back({"Booster", 0.1, 0.012, 0.012, 0.0004, 700.0, NoseShape::Conical, 1.0, 1});
    d.fins.push_back({"Booster fins", 3, 0.41, 0.0016, 160.0, FinCrossSection::Rounded,
                      TrapezoidalFin(0.06, 0.04, 0.03, 0.05), 1});
    d.masses.push_back({"Booster ballast", 0.002, 0.38, 0.05, 0.01, 0.0, 1});
    d.mounts.push_back({0.47, 0.018, 1, 1});
    return d;
}

TEST(RocketryTest, StagesLightAndDropInTurn) {
    MotorPlan plan(TestMotor());
    plan.boosters = {{TestMotor(), 0.5, 1.0}, {TestMotor(), 0.0, 0.25}};
    const auto times = TimesOf(plan);
    ASSERT_EQ(times.size(), 3U);
    EXPECT_DOUBLE_EQ(times[2].ignition, 0.0);
    EXPECT_DOUBLE_EQ(times[2].drop, 1.6);
    EXPECT_DOUBLE_EQ(times[1].ignition, 1.85);
    EXPECT_DOUBLE_EQ(times[1].burnout, 3.45);
    EXPECT_DOUBLE_EQ(times[1].drop, 3.95);
    EXPECT_DOUBLE_EQ(times[0].ignition, 4.95);
}

TEST(RocketryTest, DroppedStagesTakeTheirWeightAlong) {
    const RocketDesign design = TwoStages();
    ASSERT_TRUE(design.Problems().empty());
    EXPECT_EQ(design.StageCount(), 2);
    const RocketDesign top = design.UpTo(0);
    EXPECT_NEAR(top.BodyLength(), 0.37, 1e-12);
    EXPECT_EQ(top.fins.size(), 1U);

    MotorPlan plan(TestMotor());
    plan.boosters = {{TestMotor(), 0.2, 0.3}};
    const StagedRocket rocket(design, plan);
    EXPECT_EQ(rocket.LastStage(1.7), 1);
    EXPECT_EQ(rocket.LastStage(1.9), 0);
    EXPECT_NEAR(rocket.Mass(0.0), EmptyMass(design).mass + 2.0 * TestMotor().totalMass, 1e-9);
    EXPECT_NEAR(rocket.Mass(1.9), EmptyMass(top).mass + TestMotor().totalMass, 1e-9);
    EXPECT_EQ(rocket.Thrust(1.9), 0.0);
    EXPECT_NEAR(rocket.Thrust(2.1 + 0.2), TestMotor().Thrust(0.2), 1e-9);
    // By hand: the balance point of what is left, with its full motor in the back.
    auto left = EmptyMass(top);
    left.Add(CylinderMass(TestMotor().totalMass, 0.37 - TestMotor().length, TestMotor().length, 0.009));
    EXPECT_NEAR(rocket.CenterOfGravity(1.9), left.centerOfGravity, 1e-9);
    EXPECT_NEAR(rocket.Margin(0), StabilityMargin(RocketAerodynamics(top), left.centerOfGravity), 1e-9);

    auto wrong = design;
    wrong.body.back().stage = 2;
    EXPECT_FALSE(wrong.Problems().empty());
}

/// The small rocket with two boosters beside its tube.
RocketDesign WithSides() {
    RocketDesign d = SmallRocket();
    SideGroup group;
    group.name = "Boosters";
    group.position = 0.2;
    group.distance = 0.022;
    group.design.body = {{"Tip", 0.03, 0.0, 0.0095, 0.001, 900.0, NoseShape::Ogive, 1.0},
                         {"Side tube", 0.15, 0.0095, 0.0095, 0.0004, 700.0}};
    group.design.fins = {{"Side fins", 1, 0.14, 0.0016, 160.0, FinCrossSection::Rounded,
                          TrapezoidalFin(0.04, 0.03, 0.02, 0.04)}};
    group.design.mounts = {{0.18, 0.018}};
    d.sides = {group};
    return d;
}

MotorPlan SidePlan() {
    MotorPlan plan(TestMotor());
    plan.sides = {{TestMotor(), 0.2, 0.0}};
    return plan;
}

TEST(RocketryTest, SideBoostersWeighAsManyRocketsBesideTheAxis) {
    const RocketDesign design = WithSides();
    ASSERT_TRUE(design.Problems().empty());
    EXPECT_NEAR(design.Tail(), 0.38, 1e-12);
    const auto one = EmptyMass(design.sides[0].design);
    const auto both = SideMass(design.sides[0]);
    EXPECT_NEAR(both.mass, 2.0 * one.mass, 1e-12);
    EXPECT_NEAR(both.centerOfGravity, 0.2 + one.centerOfGravity, 1e-12);
    EXPECT_NEAR(EmptyMass(design).mass, EmptyMass(SmallRocket()).mass + both.mass, 1e-12);

    auto wrong = design;
    wrong.sides[0].count = 1;
    EXPECT_FALSE(wrong.Problems().empty());
    wrong = design;
    wrong.sides[0].stage = 1;
    EXPECT_FALSE(wrong.Problems().empty());
    wrong = design;
    wrong.sides[0].design.sides = design.sides;
    EXPECT_FALSE(wrong.Problems().empty());
}

TEST(RocketryTest, SideFinsAllAroundHoldTheRocketStraight) {
    auto design = WithSides();
    const double without = RocketAerodynamics(SmallRocket()).Normal(0.3).centerOfPressure;
    const double pair = RocketAerodynamics(design).Normal(0.3).centerOfPressure;
    // One fin on each of two boosters lies in one plane and does nothing in the worst wind. With
    // four boosters, two of the fins always stand across the wind.
    design.sides[0].count = 4;
    const double four = RocketAerodynamics(design).Normal(0.3).centerOfPressure;
    EXPECT_GT(four, pair + 0.005);
    EXPECT_GT(four, without);
    // A pair on each booster, turned by a right angle on every other one, is even as well.
    design = WithSides();
    design.sides[0].design.fins[0].count = 4;
    EXPECT_GT(RocketAerodynamics(design).Normal(0.3).centerOfPressure, pair + 0.005);
}

TEST(RocketryTest, SideBoostersBurnAlongAndDropOff) {
    const RocketDesign design = WithSides();
    const StagedRocket rocket(design, SidePlan());
    EXPECT_NEAR(rocket.SideTimes(0).drop, 1.8, 1e-12);
    ASSERT_EQ(rocket.Phases().size(), 2U);
    EXPECT_EQ(rocket.PhaseAt(1.7), 0U);
    EXPECT_EQ(rocket.PhaseAt(1.9), 1U);
    EXPECT_TRUE(rocket.HasSide(0, 1.7));
    EXPECT_FALSE(rocket.HasSide(0, 1.9));
    EXPECT_NEAR(rocket.Thrust(0.2), 3.0 * TestMotor().Thrust(0.2), 1e-9);
    EXPECT_NEAR(rocket.Mass(0.0), EmptyMass(design).mass + 3.0 * TestMotor().totalMass, 1e-9);
    const double alone = EmptyMass(SmallRocket()).mass + TestMotor().totalMass - TestMotor().propellantMass;
    EXPECT_NEAR(rocket.Mass(1.9), alone, 1e-9);
    const StagedRocket small(SmallRocket(), MotorPlan(TestMotor()));
    EXPECT_NEAR(rocket.CenterOfGravity(1.9), small.CenterOfGravity(1.9), 1e-9);
    EXPECT_NEAR(rocket.Aerodynamics(1.9).Normal(0.3).centerOfPressure,
                RocketAerodynamics(SmallRocket()).Normal(0.3).centerOfPressure, 1e-9);

    const auto boosted = EstimateVerticalFlight(design, SidePlan());
    EXPECT_GT(boosted.apogee, 1.2 * EstimateVerticalFlight(SmallRocket(), TestMotor()).apogee);
    ASSERT_EQ(boosted.sides.size(), 1U);
    EXPECT_GT(boosted.sides[0].dropHeight, 10.0);
}

TEST(RocketryTest, SideBoostersWithoutAMotorStay) {
    auto plan = SidePlan();
    plan.sides[0].motor.reset();
    const StagedRocket empty(WithSides(), plan);
    EXPECT_TRUE(empty.HasSide(0, 100.0));
    auto pods = WithSides();
    pods.sides[0].dropsOff = false;
    const StagedRocket stay(pods, SidePlan());
    EXPECT_TRUE(stay.HasSide(0, 100.0));
    EXPECT_NEAR(stay.Thrust(0.2), 3.0 * TestMotor().Thrust(0.2), 1e-9);
    EXPECT_EQ(EstimateVerticalFlight(pods, SidePlan()).sides[0].dropHeight, 0.0);
}

TEST(RocketryTest, FlutterSpeedMatchesTheReport) {
    // The example of NACA TN 4197: a wing with an aspect ratio of 2 for one panel and no taper,
    // 4 % thick. The report reads 1.25 million psi for a modulus that reaches Mach 1 at sea level.
    FinSet wing;
    wing.outline = TrapezoidalFin(0.1, 0.1, 0.0, 0.2);
    wing.thickness = 0.004;
    wing.crossSection = FinCrossSection::Airfoil;
    wing.shearModulus = 1.25e6 * 6894.757;
    const Air ground = StandardAir(0.0);
    ASSERT_TRUE(FlutterPressure(wing));
    EXPECT_NEAR(std::sqrt(2.0 * *FlutterPressure(wing) / ground.density) / ground.soundSpeed, 1.0, 0.02);

    // A flat plate is twice as stiff against twisting as a solid airfoil of the same thickness.
    auto flat = wing;
    flat.crossSection = FinCrossSection::Square;
    EXPECT_NEAR(*FlutterPressure(flat), 2.0 * *FlutterPressure(wing), 1e-6 * *FlutterPressure(flat));
    flat.thickness *= 2.0;
    EXPECT_NEAR(*FlutterPressure(flat), 16.0 * *FlutterPressure(wing), 1e-6 * *FlutterPressure(flat));
    flat.shearModulus = 0.0;
    EXPECT_FALSE(FlutterPressure(flat));
}

TEST(RocketryTest, SideForceOnAFinMatchesTheStabilityCalculation) {
    auto design = SmallRocket();
    design.fins[0].outline = TrapezoidalFin(0.05, 0.05, 0.0, 0.04);
    auto bare = design;
    bare.fins.clear();
    const RocketAerodynamics with(design);
    const double pressure = 5000.0;
    const double angle = 0.05;
    const double all = (with.Normal(0.3).slope - RocketAerodynamics(bare).Normal(0.3).slope) * with.ReferenceArea() * pressure * angle;
    // Of three fins, one and a half stand across the wind.
    EXPECT_NEAR(1.5 * FinSideForce(design.fins[0], 0.012, pressure, 0.3, angle), all, 0.02 * all);
    EXPECT_EQ(FinSideForce(FinSet{}, 0.012, pressure, 0.3, angle), 0.0);
}

TEST(RocketryTest, TubesBuckleAsNasaCalculatesIt) {
    // Radius over thickness is 100 here, so phi is 0.625 and 1 - e^-phi is 0.46474.
    BodySection tube{"Tube", 0.5, 0.1005, 0.1005, 0.001, 680.0};
    tube.youngsModulus = 70.0e9;
    tube.crushStrength = 1.0e12;
    const auto strength = StrengthOf(tube);
    ASSERT_TRUE(strength);
    EXPECT_NEAR(strength->force, 2.0 * std::numbers::pi * 0.1 * 0.001 * 423.5e6 * (1.0 - 0.901 * 0.46474), 10.0);
    EXPECT_NEAR(strength->moment, std::numbers::pi * 0.01 * 0.001 * 423.5e6 * (1.0 - 0.731 * 0.46474), 1.0);

    tube.crushStrength = 11.0e6;
    EXPECT_NEAR(StrengthOf(tube)->force, 2.0 * std::numbers::pi * 0.1 * 0.001 * 11.0e6, 1e-3);
    tube.wallThickness = 1.0; // Solid
    EXPECT_NEAR(StrengthOf(tube)->force, std::numbers::pi * 0.1005 * 0.1005 * 11.0e6, 1e-3);
    EXPECT_NEAR(StrengthOf(tube)->moment, std::numbers::pi * std::pow(0.1005, 3) / 4.0 * 11.0e6, 1e-3);

    auto unknown = tube;
    unknown.crushStrength = 0.0;
    EXPECT_FALSE(StrengthOf(unknown));
    auto cone = tube;
    cone.aftRadius = 0.05;
    EXPECT_FALSE(StrengthOf(cone));
}

TEST(RocketryTest, AirBendsATubeLikeAFreeRod) {
    // Nearly all of the weight is in the tube, and without fins the air pushes on the nose only.
    RocketDesign design;
    design.body = {{"Nose", 0.001, 0.0, 0.02, 0.0005, 1.0}, {"Tube", 1.0, 0.02, 0.02, 0.001, 2000.0}};
    design.body[1].youngsModulus = 2.0e9;
    design.body[1].crushStrength = 11.0e6;
    design.mounts = {{1.001, 0.018}};
    auto motor = TestMotor();
    motor.totalMass = 1.1e-6;
    motor.propellantMass = 1.0e-6;
    VerticalFlight flight;
    flight.liftsOff = true;
    flight.moments = {{10.0, 0.0, 100.0}}; // After the burnout
    const auto checks = CheckTubes(design, motor, flight, {});
    ASSERT_EQ(checks.size(), 1U);

    const Air air = StandardAir(0.0);
    const RocketAerodynamics aerodynamics(design);
    const double area = 0.5 * air.density * 1.0e4 * aerodynamics.ReferenceArea();
    const auto drag = aerodynamics.Drag(100.0, air);
    const double push = 2.0 * area * kTubeLoadAngle * std::numbers::pi / 180.0;
    double most = 0.0;
    for (int i = 0; i <= 8; ++i) {
        const double x = i / 8.0;
        const double bending = push * x * (1.0 - x) * (1.0 - x); // A force at the end of a free rod
        const double force = std::max(0.0, area * (drag.Total() * (1.0 - x) - drag.base));
        most = std::max(most, bending / checks[0].strength->moment + force / checks[0].strength->force);
    }
    EXPECT_GT(most, 0.01);
    EXPECT_NEAR(checks[0].share, most, 0.01 * most);
}

TEST(RocketryTest, TubesCarryTheThrustInTheFlight) {
    auto design = SmallRocket();
    design.body.push_back(design.body[1]); // A short last piece feels the whole thrust and no bending.
    design.body[2].name = "Last";
    design.body[2].length = 1.0e-4;
    for (auto& section : design.body) {
        section.youngsModulus = 2.0e9;
        section.crushStrength = 11.0e6;
    }
    const auto flight = EstimateVerticalFlight(design, TestMotor());
    const auto checks = CheckTubes(design, TestMotor(), flight, {});
    ASSERT_EQ(checks.size(), 2U);
    EXPECT_NEAR(checks[1].share * checks[1].strength->force, TestMotor().PeakThrust(), 0.03 * TestMotor().PeakThrust());
    EXPECT_GT(checks[0].share, 0.0);
    EXPECT_LT(checks[0].share, 0.5);
    EXPECT_EQ(CheckTubes(design)[0].share, 0.0);

    auto sides = WithSides();
    for (auto& section : sides.sides[0].design.body) {
        section.youngsModulus = 2.0e9;
        section.crushStrength = 11.0e6;
    }
    const auto beside = CheckTubes(sides, SidePlan(), EstimateVerticalFlight(sides, SidePlan()), {});
    ASSERT_GE(beside.size(), 2U);
    EXPECT_FALSE(beside.front().strength);
    ASSERT_TRUE(beside.back().strength);
    EXPECT_NEAR(beside.back().share * beside.back().strength->force, SidePlan().sides[0].motor->PeakThrust(), 1e-6);
}

TEST(RocketryTest, PrintedMaterialsHaveTheirStiffnessAndStrength) {
    for (const auto& material : spark3d::rocketry::RocketMaterials()) {
        if (std::string(material.name).find("printed") != std::string::npos) {
            EXPECT_GT(material.shearModulus, 0.0) << material.name;
            EXPECT_GT(material.youngsModulus, 0.0) << material.name;
            EXPECT_GT(material.crushStrength, 0.0) << material.name;
        }
    }
}

TEST(RocketryTest, FinsAreCheckedWhileTheyAreOnTheRocket) {
    auto design = TwoStages();
    for (auto& fins : design.fins) {
        fins.shearModulus = 138.0e6;
    }
    design.fins.push_back(design.fins.front()); // One of a material that is not known
    design.fins.back().shearModulus = 0.0;
    MotorPlan plan(TestMotor());
    plan.boosters = {{TestMotor(), 0.0, 0.0}};
    const LaunchConditions conditions;
    const auto flight = EstimateVerticalFlight(design, plan, conditions);
    const auto checks = CheckFins(design, plan, flight, conditions);
    ASSERT_EQ(checks.size(), 3U);
    EXPECT_FALSE(checks[2].flutterSpeed);
    // The top stage flies on faster after the booster has dropped off.
    const double speed = checks[0].share * *checks[0].flutterSpeed;
    EXPECT_NEAR(speed, flight.maxSpeed, 0.03 * flight.maxSpeed);
    EXPECT_LT(checks[1].share * *checks[1].flutterSpeed, 0.9 * speed);
    EXPECT_EQ(CheckFins(design)[0].share, 0.0);
    EXPECT_EQ(CheckFins(design)[0].flutterSpeed, checks[0].flutterSpeed);

    auto sides = WithSides();
    sides.sides[0].design.fins[0].shearModulus = 138.0e6;
    const auto beside = CheckFins(sides, SidePlan(), EstimateVerticalFlight(sides, SidePlan()), conditions);
    ASSERT_EQ(beside.size(), 2U);
    EXPECT_EQ(beside[1].name, "Side fins");
    EXPECT_GT(beside[1].share, 0.0);
}

TEST(RocketryTest, SecondStageFliesHigherThanOne) {
    const RocketDesign design = TwoStages();
    MotorPlan plan(TestMotor());
    plan.boosters = {{TestMotor(), 0.0, 0.0}};
    const auto two = EstimateVerticalFlight(design, plan);
    const auto one = EstimateVerticalFlight(design.UpTo(0), TestMotor());
    EXPECT_GT(two.apogee, 1.2 * one.apogee);
    EXPECT_NEAR(two.burnTime, 3.2, 1e-9);
    ASSERT_EQ(two.stages.size(), 2U);
    EXPECT_GT(two.stages[1].dropHeight, 10.0);
    EXPECT_LT(two.stages[1].dropHeight, two.apogee);
    EXPECT_NEAR(two.stages[1].margin, two.marginAtLaunch, 1e-12);

    // It has turned over long before a motor that waits this long.
    plan.boosters.front().lightDelay = 30.0;
    EXPECT_TRUE(EstimateVerticalFlight(design, plan).turnsTooEarly);
}

TEST(RocketryTest, EqualMotorsPushTogether) {
    RocketDesign design = SmallRocket();
    design.mounts.front().count = 3;
    Motor triple = TestMotor();
    triple.propellantMass *= 3.0;
    triple.totalMass *= 3.0;
    for (auto& p : triple.curve) {
        p.thrust *= 3.0;
    }
    const auto three = EstimateVerticalFlight(design, TestMotor());
    const auto one = EstimateVerticalFlight(SmallRocket(), triple);
    EXPECT_NEAR(three.apogee, one.apogee, 1e-6);
    EXPECT_NEAR(three.marginAtLaunch, one.marginAtLaunch, 1e-9);
}

TEST(RocketryTest, WeakMotorStaysOnThePad) {
    RocketDesign design = SmallRocket();
    design.masses.push_back({"Ballast", 2.0, 0.2, 0.05, 0.01});
    const VerticalFlight flight = EstimateVerticalFlight(design, TestMotor());
    EXPECT_FALSE(flight.liftsOff);
    EXPECT_EQ(flight.apogee, 0.0);
}

TEST(RocketryTest, RocketWithoutFinsIsUnstable) {
    RocketDesign design = SmallRocket();
    design.fins.clear();
    const double center = EmptyMass(design).centerOfGravity;
    EXPECT_LT(StabilityMargin(RocketAerodynamics(design), center), 0.0);
    // Two fins do nothing against a wind from their flat side.
    design.fins = SmallRocket().fins;
    design.fins.front().count = 2;
    EXPECT_LT(StabilityMargin(RocketAerodynamics(design), center), 0.0);
    design.fins.front().count = 3;
    EXPECT_GT(StabilityMargin(RocketAerodynamics(design), center), 1.0);
}

TEST(RocketryTest, TwoFinsInFrontCountForTheirWorstDirection) {
    const RocketDesign plain = SmallRocket();
    RocketDesign front = plain;
    front.fins.push_back(plain.fins.front());
    front.fins.back().count = 2;
    front.fins.back().position = 0.1;
    RocketDesign four = front;
    four.fins.back().count = 4;
    const double two = RocketAerodynamics(front).Normal(0.3).centerOfPressure;
    EXPECT_LT(two, RocketAerodynamics(plain).Normal(0.3).centerOfPressure - 0.01);
    // Of four fins, two stand across the wind.
    EXPECT_NEAR(two, RocketAerodynamics(four).Normal(0.3).centerOfPressure, 1e-6);
}

TEST(RocketryTest, NoseShapesReachBothEnds) {
    for (const NoseShape shape : {NoseShape::Conical, NoseShape::Ogive, NoseShape::Ellipsoid, NoseShape::PowerSeries,
                                  NoseShape::ParabolicSeries, NoseShape::HaackSeries}) {
        BodySection s{"Nose", 0.1, 0.0, 0.02, 0.0, 0.0, shape, 0.3};
        EXPECT_NEAR(s.RadiusAt(0.0), 0.0, 1e-9);
        EXPECT_NEAR(s.RadiusAt(0.1), 0.02, 1e-9);
        double last = 0.0;
        for (int i = 1; i <= 50; ++i) {
            const double r = s.RadiusAt(0.002 * i);
            EXPECT_GE(r, last - 1e-9);
            last = r;
        }
        // A boattail is the same shape the other way around.
        BodySection tail{"Tail", 0.1, 0.02, 0.0, 0.0, 0.0, shape, 0.3};
        EXPECT_NEAR(tail.RadiusAt(0.03), s.RadiusAt(0.07), 1e-9);
    }
}

TEST(RocketryTest, NotchInAFinTakesItsWeightAway) {
    RocketDesign design;
    BodySection body;
    body.length = 0.5;
    body.foreRadius = body.aftRadius = 0.0125;
    body.wallThickness = 0.0005;
    design.body.push_back(body);
    FinSet fins;
    fins.count = 1;
    fins.position = 0.4;
    fins.thickness = 0.002;
    fins.density = 1000.0;
    // 80 x 40 mm with a slot of 20 x 20 mm from the outer edge, 10 mm behind the front
    fins.outline = {{0.0, 0.0}, {0.0, 0.04}, {0.01, 0.04}, {0.01, 0.02}, {0.03, 0.02}, {0.03, 0.04}, {0.08, 0.04}, {0.08, 0.0}};
    EXPECT_EQ(OutlineProblem(fins.outline), "");
    design.fins.push_back(fins);
    const auto fin = EmptyMass(design);
    EXPECT_NEAR(fin.mass, 1000.0 * 0.002 * (0.08 * 0.04 - 0.02 * 0.02), 1e-9);
    EXPECT_NEAR(fin.centerOfGravity, 0.4 + (0.0032 * 0.04 - 0.0004 * 0.02) / 0.0028, 1e-9);
}

TEST(RocketryTest, FinCornersThatMakeNoFinAreNamed) {
    const auto problem = [](std::vector<FinPoint> outline) { return OutlineProblem(outline); };
    EXPECT_EQ(problem(TrapezoidalFin(0.05, 0.03, 0.025, 0.035)), "");
    EXPECT_EQ(problem(TrapezoidalFin(0.05, 0.0, 0.025, 0.035)), "Two corners of the fins lie in the same place");
    EXPECT_NE(problem({{0.0, 0.0}, {0.05, 0.0}}).find("three"), std::string::npos);
    EXPECT_NE(problem({{0.0, 0.0}, {0.02, 0.03}, {0.05, 0.01}}).find("on the tube"), std::string::npos);
    EXPECT_NE(problem({{0.05, 0.0}, {0.02, 0.03}, {0.0, 0.0}}).find("behind"), std::string::npos);
    EXPECT_NE(problem({{0.0, 0.0}, {0.02, 0.0}, {0.03, 0.03}, {0.05, 0.0}}).find("Corner 2"), std::string::npos);
    EXPECT_NE(problem({{0.0, 0.0}, {0.04, 0.03}, {0.01, 0.03}, {0.05, 0.0}}).find("cross"), std::string::npos);
    EXPECT_NE(problem({{0.0, 0.0}, {0.02, 0.04}, {0.02, 0.02}, {0.02, 0.05}, {0.05, 0.0}}).find("back over"), std::string::npos);
    EXPECT_NE(problem({{0.0, 0.0}, {0.02, std::nan("")}, {0.05, 0.0}}).find("can't be used"), std::string::npos);
}

TEST(RocketryTest, ProblemsNameThePart) {
    EXPECT_FALSE(RocketDesign{}.Problems().empty());
    RocketDesign design = SmallRocket();
    EXPECT_TRUE(design.Problems().empty());
    design.fins.front().position = 0.35;
    ASSERT_EQ(design.Problems().size(), 1u);
    EXPECT_NE(design.Problems().front().find("Fins"), std::string::npos);
    design = SmallRocket();
    design.body.front().length = std::nan("");
    EXPECT_FALSE(design.Problems().empty());
    design = SmallRocket();
    design.fins.front().outline = {{0.0, 0.0}, {0.05, 0.0}};
    EXPECT_FALSE(design.Problems().empty());
}

TEST(RocketryTest, StandardAirMatchesThePublishedTable) {
    // ICAO standard atmosphere.
    EXPECT_NEAR(StandardAir(0.0).density, 1.225, 0.0005);
    EXPECT_NEAR(StandardAir(0.0).soundSpeed, 340.29, 0.05);
    EXPECT_NEAR(StandardAir(0.0).kinematicViscosity, 1.4607e-5, 2e-8);
    EXPECT_NEAR(StandardAir(11000.0).pressure, 22632.0, 5.0);
    EXPECT_NEAR(StandardAir(11000.0).temperature, 216.65, 0.01);
    EXPECT_NEAR(StandardAir(20000.0).pressure, 5474.9, 2.0);
    EXPECT_NEAR(StandardAir(32000.0).pressure, 868.02, 1.0);
}

TEST(RocketryTest, ReadsRaspMotors) {
    const MotorFile file = ReadRaspMotors("; a comment\r\n"
                                          "X10 18 70 3-5-P 0.011 0.024 Test Maker\r\n"
                                          "  0.1 5\r\n  0.2 12.0\r\n0.4 5\r\n1.4 5\r\n1.6 0\r\n;\r\n"
                                          "Y20 24 95 0 0.02 0.05 Other\n0.5 20\n1.0 0\n");
    EXPECT_TRUE(file.problems.empty());
    ASSERT_EQ(file.motors.size(), 2u);
    const Motor& motor = file.motors.front();
    EXPECT_EQ(motor.name, "X10");
    EXPECT_EQ(motor.manufacturer, "Test Maker");
    EXPECT_EQ(motor.delays, (std::vector<double>{3.0, 5.0}));
    EXPECT_DOUBLE_EQ(motor.diameter, 0.018);
    EXPECT_NEAR(motor.TotalImpulse(), 8.3, 1e-9);
    EXPECT_EQ(motor.ImpulseClass(), "C");
    EXPECT_NEAR(motor.PeakThrust(), 12.0, 1e-12);
    EXPECT_NEAR(motor.Thrust(0.3), 8.5, 1e-9);
    EXPECT_EQ(motor.Thrust(-1.0), 0.0);
    EXPECT_EQ(motor.Thrust(2.0), 0.0);
    EXPECT_NEAR(motor.Mass(0.0), 0.024, 1e-12);
    EXPECT_NEAR(motor.Mass(5.0), 0.013, 1e-12);
}

TEST(RocketryTest, OneBadMotorDoesNotHideTheOthers) {
    const MotorFile file = ReadRaspMotors("BAD 18 70 0 0.03 0.02 Test\n0.1 5\n0.2 0\n"
                                          "what is this\n"
                                          "GOOD 18 70 0 0.01 0.02 Test\n0.1 5\n0.2 0\n"
                                          "BACK 18 70 0 0.01 0.02 Test\n0.3 5\n0.2 0\n"
                                          "NONE 18 70 0 0.01 0.02 Test\n");
    ASSERT_EQ(file.motors.size(), 1u);
    EXPECT_EQ(file.motors.front().name, "GOOD");
    EXPECT_EQ(file.problems.size(), 4u);
}

TEST(RocketryTest, ReadsRockSimMotors) {
    const MotorFile file = ReadRockSimMotors(
        "<?xml version='1.0'?><!-- <engine code='no'/> --><engine-database><engine-list>\n"
        "<engine mfg=\"A &amp; B\" code=\"Z7\" dia=\"18.\" len=\"70.\" propWt=\"11.\" initWt=\"24\" delays=\"4,6\">\n"
        "<comments>text</comments><data>\n<eng-data t=\"0.\" f=\"0.\" m=\"11.\" cg=\"35.\"/>\n"
        "<eng-data f=\"5.\" t=\"0.1\" m=\"9.\" cg=\"35.\"/><eng-data t=\"1.1\" f=\"0.\"/>\n"
        "</data></engine></engine-list></engine-database>");
    EXPECT_TRUE(file.problems.empty());
    ASSERT_EQ(file.motors.size(), 1u);
    EXPECT_EQ(file.motors.front().name, "Z7");
    EXPECT_EQ(file.motors.front().manufacturer, "A & B");
    EXPECT_NEAR(file.motors.front().TotalImpulse(), 2.75, 1e-9);
    EXPECT_NEAR(file.motors.front().totalMass, 0.024, 1e-12);
    EXPECT_EQ(file.motors.front().delays, (std::vector<double>{4.0, 6.0}));
}

TEST(RocketryTest, DamagedMotorFilesAreRefusedCleanly) {
    for (const char* text : {"", "<", "<engine", "<engine code=", "<engine code=\"x", "<!--", "<engine code='x'>", "< / >"}) {
        const MotorFile file = ReadRockSimMotors(text);
        EXPECT_TRUE(file.motors.empty()) << text;
        EXPECT_FALSE(file.problems.empty()) << text;
    }
    EXPECT_TRUE(ReadRaspMotors("").motors.empty());
}

TEST(RocketryTest, ImpulseClassesDouble) {
    Motor motor;
    const auto name = [&](double impulse) {
        motor.curve = {{0.0, impulse}, {1.0, impulse}, {1.0, 0.0}};
        return motor.ImpulseClass();
    };
    EXPECT_EQ(name(0.6), "1/4A");
    EXPECT_EQ(name(1.2), "1/2A");
    EXPECT_EQ(name(2.5), "A");
    EXPECT_EQ(name(2.6), "B");
    EXPECT_EQ(name(10.0), "C");
    EXPECT_EQ(name(159.0), "G");
    EXPECT_EQ(name(161.0), "H");
    EXPECT_EQ(name(40000.0), "O");
}

} // namespace
