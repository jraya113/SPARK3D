#include "spark3d/aircraft/airplane_flight.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace spark3d::aircraft {
namespace {

constexpr double kRadians = std::numbers::pi / 180.0;

/// A model airplane of 2.4 kg and 2.9 m. The values are those that AVL calculates for it, with an
/// estimate of the friction. Its center of gravity is where the analysis had it.
Airplane ModelAirplane() {
    Airplane a;
    a.air.areaMm2 = 572438;
    a.air.spanMm = 2925;
    a.air.chordMm = 201.9;
    a.air.centerOfGravity = {85.6, 0, 19.1};
    for (double angle = -4.0; angle <= 12.0; angle += 2.0) {
        AeroPoint p;
        p.angleDeg = angle;
        p.lift = 0.003 + 5.65 * angle * kRadians;
        p.inducedDrag = 0.026 * p.lift * p.lift;
        p.drag = 0.012 + p.inducedDrag;
        p.pitch = 0.037 - 0.974 * angle * kRadians;
        p.liftByAngle = 5.65;
        p.pitchByAngle = -0.974;
        p.sideBySlip = -0.110;
        p.rollBySlip = -0.112;
        p.yawBySlip = 0.0168;
        p.liftByPitchRate = 8.5;
        p.pitchByPitchRate = -13.9;
        p.sideByRollRate = -0.21;
        p.rollByRollRate = -0.629;
        p.yawByRollRate = -0.0156;
        p.sideByYawRate = 0.059;
        p.rollByYawRate = 0.0418;
        p.yawByYawRate = -0.0125;
        p.controls = {{"elevator", 0.268, 0, 0, -1.064, 0},
                      {"aileron", 0, -0.10, -0.297, 0, 0.003},
                      {"rudder", 0, 0.054, 0.0013, 0, -0.0159}};
        a.air.points.push_back(p);
    }
    a.massKg = 2.4;
    a.centerOfGravity = a.air.centerOfGravity;
    a.inertia = {0.38, 0.25, 0.62, 0.0};
    a.propeller = {-450, 0, 19.1};
    a.drive.motorCount = 1;
    a.drive.motor = {960.0, 0.117, 0.45, 20.0};
    a.drive.propeller = {
        9.4 * 25.4,
        {{0.0, 0.1288, 0.0666}, {0.2504, 0.1015, 0.0520}, {0.5004, 0.0538, 0.0358}, {0.7291, -0.0001, 0.0061}}};
    a.drive.battery = {4, 3.7, 5000.0, 0.02, 0.8};
    return a;
}

flight::FlightStart Level(double speed, const Trim& trim) {
    flight::FlightStart start;
    start.heightM = 100.0;
    start.velocity = {speed, 0, 0};
    start.pitchDeg = trim.angleOfAttackDeg;
    return start;
}

TEST(AirplaneFlightTest, TrimBalancesTheForces) {
    const Airplane a = ModelAirplane();
    const auto trim = FindTrim(a, 12.0);
    ASSERT_TRUE(trim) << trim.error;
    const double pressure = 0.5 * 1.225 * 12.0 * 12.0 * 0.572438;
    const double lift = 2.4 * 9.80665 / pressure;
    EXPECT_NEAR(trim.value.angleOfAttackDeg, lift / 5.65 / kRadians, 0.6);
    EXPECT_NEAR(trim.value.thrustN, pressure * (0.012 + 0.026 * lift * lift), 0.05);
    EXPECT_NEAR(trim.value.drive.thrustN, trim.value.thrustN, 1.0e-3);
    EXPECT_GT(trim.value.throttle, 0.2);
    EXPECT_LT(trim.value.throttle, 0.9);
    // Slower flight needs a larger angle, and the elevator up
    const auto slow = FindTrim(a, 9.5);
    ASSERT_TRUE(slow) << slow.error;
    EXPECT_GT(slow.value.angleOfAttackDeg, trim.value.angleOfAttackDeg + 1.0);
    EXPECT_LT(slow.value.elevatorDeg, trim.value.elevatorDeg - 1.0);
}

TEST(AirplaneFlightTest, ElectronicsTakePowerTooEvenInAGlide) {
    Airplane a = ModelAirplane();
    const auto alone = FindTrim(a, 12.0);
    a.otherPowerW = 15.0;
    const auto camera = FindTrim(a, 12.0);
    ASSERT_TRUE(alone) << alone.error;
    ASSERT_TRUE(camera) << camera.error;
    const auto watts = [](const Trim& trim) { return trim.drive.batteryCurrentA * trim.drive.batteryVoltage; };
    EXPECT_NEAR(watts(camera.value) - watts(alone.value), 15.0, 0.5);
    EXPECT_NEAR(camera.value.thrustN, alone.value.thrustN, 1.0e-6);
}

TEST(AirplaneFlightTest, TrimFailsWhenItCannotFly) {
    EXPECT_NE(FindTrim(ModelAirplane(), 5.0).error.find("too slow"), std::string::npos);
    Airplane a = ModelAirplane();
    a.air.points.erase(a.air.points.begin(), a.air.points.begin() + 3); // From 2 degrees on
    EXPECT_NE(FindTrim(a, 60.0).error.find("smaller angle"), std::string::npos);
    a = ModelAirplane();
    a.bodyDragMm2 = 300000;
    EXPECT_NE(FindTrim(a, 12.0).error.find("too weak"), std::string::npos);
    a = ModelAirplane();
    a.pitchControl = 7;
    EXPECT_FALSE(FindTrim(a, 12.0));
    a.air.points.resize(1);
    EXPECT_FALSE(FindTrim(a, 12.0));
    EXPECT_FALSE(MakeVehicle(a));
}

TEST(AirplaneFlightTest, FliesOnAtItsTrim) {
    const Airplane a = ModelAirplane();
    const auto trim = FindTrim(a, 12.0);
    ASSERT_TRUE(trim) << trim.error;
    const auto flown = FlyAirplane(a, Level(12.0, trim.value), 20.0, trim.value);
    ASSERT_TRUE(flown) << flown.error;
    EXPECT_EQ(flown.value.problem, "");
    for (const auto& s : flown.value.record) {
        ASSERT_NEAR(s.heightAboveGround, 100.0, 1.0) << s.time;
        ASSERT_NEAR(s.airspeed, 12.0, 0.3) << s.time;
        ASSERT_NEAR(s.angleOfAttack / kRadians, trim.value.angleOfAttackDeg, 0.3) << s.time;
    }
    EXPECT_NEAR(flown.value.record.back().position.x, 240.0, 3.0);
}

TEST(AirplaneFlightTest, SwingsLikeTheTheorySays) {
    // Started too fast, an airplane climbs and sinks slowly. Without damping in pitch the period is
    // pi * sqrt(2) * v / g. The damping of a light airplane makes it longer, by the root of
    // 1 + (damping in pitch * lift slope / (mass * v)) / stiffness in pitch.
    const Airplane a = ModelAirplane();
    const auto trim = FindTrim(a, 12.0);
    ASSERT_TRUE(trim) << trim.error;
    const auto flown = FlyAirplane(a, Level(12.8, trim.value), 20.0, trim.value);
    ASSERT_TRUE(flown) << flown.error;
    std::vector<double> tops;
    const auto& r = flown.value.record;
    for (std::size_t i = 1; i + 1 < r.size(); ++i) {
        if (r[i].position.z > r[i - 1].position.z && r[i].position.z >= r[i + 1].position.z) {
            tops.push_back(r[i].time);
        }
    }
    ASSERT_GE(tops.size(), 2U);
    const double force = 0.5 * 1.225 * 12.0 * 12.0 * 0.572438;
    const double damping = 13.9 * force * 0.2019 * 0.2019 / (2.0 * 12.0);
    const double stiffness = 0.974 * force * 0.2019;
    const double longer = std::sqrt(1.0 + damping * 5.65 * force / (2.4 * 12.0) / stiffness);
    EXPECT_NEAR(tops[1] - tops[0], std::numbers::pi * std::numbers::sqrt2 * 12.0 / 9.80665 * longer, 0.5);
}

TEST(AirplaneFlightTest, TurnsOverWithTheWeightTooFarBack) {
    Airplane a = ModelAirplane();
    a.centerOfGravity.x = 135; // Behind the neutral point at 120 mm
    const auto trim = FindTrim(a, 12.0);
    ASSERT_TRUE(trim) << trim.error;
    auto start = Level(12.0, trim.value);
    start.pitchDeg += 0.5; // A little gust
    const auto flown = FlyAirplane(a, start, 10.0, trim.value);
    ASSERT_TRUE(flown) << flown.error;
    EXPECT_TRUE(std::ranges::any_of(flown.value.record, [&](const auto& s) {
        return std::abs(s.angleOfAttack / kRadians - trim.value.angleOfAttackDeg) > 5.0;
    }));
}

TEST(AirplaneFlightTest, ControlsTurnItTheRightWay) {
    const Airplane a = ModelAirplane();
    const auto trim = FindTrim(a, 12.0);
    ASSERT_TRUE(trim) << trim.error;
    const auto turnRate = [&](double elevator, double aileron, double rudder) {
        const auto pilot = [&](const flight::FlightSample&) {
            return AirplaneControls{trim.value.throttle, {trim.value.elevatorDeg + elevator, aileron, rudder}};
        };
        const auto flown = FlyAirplane(a, Level(12.0, trim.value), 0.2, trim.value, pilot);
        EXPECT_TRUE(flown) << flown.error;
        return flown.value.record.back().turnRate; // X forward, Y left, Z up
    };
    EXPECT_GT(turnRate(5, 0, 0).y, 0.05);  // Elevator down: nose down
    EXPECT_LT(turnRate(0, 5, 0).x, -0.05); // Right aileron down: rolls left
    EXPECT_GT(turnRate(0, 0, 5).z, 0.01);  // Rudder left: nose left

    // The roll rate follows from the balance of aileron and damping, before the airplane slips sideways.
    const auto pilot = [&](const flight::FlightSample&) {
        return AirplaneControls{trim.value.throttle, {trim.value.elevatorDeg, 5, 0}};
    };
    const auto flown = FlyAirplane(a, Level(12.0, trim.value), 0.15, trim.value, pilot);
    ASSERT_TRUE(flown) << flown.error;
    EXPECT_NEAR(flown.value.record.back().turnRate.x, -0.297 / 0.629 * 5 * kRadians * 2 * 12.0 / 2.925, 0.03);
}

TEST(AirplaneFlightTest, GlidesWhenTheBatteryIsEmptyAndSurvivesAStall) {
    Airplane a = ModelAirplane();
    const auto trim = FindTrim(a, 12.0);
    ASSERT_TRUE(trim) << trim.error;
    a.drive.battery.capacityMah = trim.value.drive.batteryCurrentA * 5.0 / 3.6 / 0.8; // For 5 seconds
    const auto empty = FlyAirplane(a, Level(12.0, trim.value), 20.0, trim.value);
    ASSERT_TRUE(empty) << empty.error;
    EXPECT_NEAR(flight::SampleAt(empty.value.record, 4.5).heightAboveGround, 100.0, 1.0);
    // Without thrust it sinks by its drag / lift
    const double glide = trim.value.thrustN / (2.4 * 9.80665);
    EXPECT_NEAR(empty.value.record.back().heightAboveGround, 100.0 - 15.0 * 12.0 * glide, 4.0);

    const auto pull = [&](const flight::FlightSample&) { return AirplaneControls{0.0, {-25, 0, 0}}; };
    const auto stalled = FlyAirplane(a, Level(12.0, trim.value), 5.0, trim.value, pull);
    ASSERT_TRUE(stalled) << stalled.error;
    EXPECT_EQ(stalled.value.problem, "");
    EXPECT_LT(stalled.value.record.back().airspeed, 40.0);
}

} // namespace
} // namespace spark3d::aircraft
