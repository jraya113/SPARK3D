#include "reference_results.hpp"

#include "spark3d/aircraft/airfoil.hpp"
#include "spark3d/aircraft/electric_drive.hpp"
#include "spark3d/aircraft/stall.hpp"
#include "spark3d/aircraft/wing.hpp"
#ifdef SPARK3D_REFERENCE_FLIGHTS
#include "spark3d/aircraft/airplane_flight.hpp"
#include "spark3d/aircraft/multirotor_flight.hpp"
#include "spark3d/aircraft/performance.hpp"
#endif

#include <gtest/gtest.h>

#include <cstddef>
#include <numbers>
#include <string>

namespace {

using namespace spark3d::aircraft;
using spark3d::tests::ReferenceResults;

ElectricDrive Drive(int motors) {
    ElectricDrive drive;
    drive.motorCount = motors;
    drive.propeller.points = {{0.0, 0.11, 0.045}, {0.3, 0.085, 0.043}, {0.6, 0.04, 0.03}, {0.9, -0.01, 0.01}};
    return drive;
}

TEST(ReferenceResultsTest, WingAndStall) {
    ReferenceResults saved("wing");
    WingSpec wing;
    const auto airfoil = NacaAirfoil("2412");
    ASSERT_TRUE(airfoil) << airfoil.error;
    wing.stations = {{0.0, 220.0, 0.0, 0.0, 2.0, airfoil.value}, {500.0, 200.0, 10.0, -1.0, 4.0, airfoil.value}, {900.0, 120.0, 45.0, -2.0, 0.0, airfoil.value}};
    const auto figures = MeasureWing(wing);
    ASSERT_TRUE(figures) << figures.error;
    saved.Check("area", figures.value.areaMm2);
    saved.Check("span", figures.value.spanMm);
    saved.Check("mean chord", figures.value.meanChordMm);
    saved.Check("quarter chord", figures.value.quarterChord.x);
    const auto stall = EstimateStall(wing, 1.8);
    ASSERT_TRUE(stall) << stall.error;
    saved.Check("stall speed", stall.value.speedMs, 1.0e-6);
    saved.Check("lift of the whole wing", stall.value.liftCoefficient, 1.0e-6);
}

TEST(ReferenceResultsTest, ElectricDrive) {
    ReferenceResults saved("electric_drive", ReferenceResults::kGeometry);
    for (const double throttle : {0.3, 0.6, 1.0}) {
        const auto state = RunDrive(Drive(4), throttle, 5.0);
        ASSERT_TRUE(state) << state.error;
        const std::string at = " at throttle " + std::to_string(throttle).substr(0, 3);
        saved.Check("turns" + at, state.value.turnsPerMinute);
        saved.Check("thrust" + at, state.value.thrustN);
        saved.Check("battery current" + at, state.value.batteryCurrentA);
        saved.Check("battery voltage" + at, state.value.batteryVoltage);
    }
    const auto hover = EstimateHover(Drive(4), 1.4, 5.0);
    ASSERT_TRUE(hover) << hover.error;
    saved.Check("hover throttle", hover.value.hover.throttle);
    saved.Check("hover minutes", hover.value.minutes);
    saved.Check("thrust to weight", hover.value.thrustToWeight);
}

#ifdef SPARK3D_REFERENCE_FLIGHTS
/// 2.4 kg and 2.9 m, as in airplane_flight_tests.cpp
Airplane ModelAirplane() {
    constexpr double kRadians = std::numbers::pi / 180.0;
    Airplane a;
    a.air.areaMm2 = 572438;
    a.air.spanMm = 2925;
    a.air.chordMm = 201.9;
    a.air.centerOfGravity = {85.6, 0, 19.1};
    for (int angle = -4; angle <= 12; angle += 2) {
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
        p.neutralPointMm = 120.0;
        p.controls = {{"elevator", 0.268, 0, 0, -1.064, 0}, {"aileron", 0, -0.10, -0.297, 0, 0.003}, {"rudder", 0, 0.054, 0.0013, 0, -0.0159}};
        a.air.points.push_back(p);
    }
    a.massKg = 2.4;
    a.centerOfGravity = a.air.centerOfGravity;
    a.inertia = {0.38, 0.25, 0.62, 0.0};
    a.propeller = {-450, 0, 19.1};
    a.drive = Drive(1);
    a.drive.motor = {960.0, 0.117, 0.45, 20.0};
    return a;
}

void CheckPlace(ReferenceResults& saved, const spark3d::flight::FlightRecord& record, double time) {
    const auto at = spark3d::flight::SampleAt(record, time);
    const std::string when = " after " + std::to_string(static_cast<int>(time)) + " s";
    saved.Check("north" + when, at.position.x, 1.0e-3);
    saved.Check("west" + when, at.position.y, 1.0e-3);
    saved.Check("height" + when, at.position.z, 1.0e-3);
    saved.Check("speed" + when, at.airspeed, 1.0e-3);
}

TEST(ReferenceResultsTest, AirplaneFliesARoute) {
    ReferenceResults saved("airplane", 1.0e-4);
    const Airplane airplane = ModelAirplane();
    for (const int speed : {10, 12, 15}) {
        const auto trim = FindTrim(airplane, speed);
        ASSERT_TRUE(trim) << trim.error;
        const std::string at = " at " + std::to_string(speed) + " m/s";
        saved.Check("angle of attack" + at, trim.value.angleOfAttackDeg);
        saved.Check("elevator" + at, trim.value.elevatorDeg);
        saved.Check("thrust" + at, trim.value.thrustN);
        saved.Check("throttle" + at, trim.value.throttle);
    }
    const auto performance = MeasurePerformance(airplane);
    ASSERT_TRUE(performance) << performance.error;
    saved.Check("static margin", performance.value.staticMargin);
    saved.Check("wing load", performance.value.wingLoadKgM2);
    const auto& speeds = performance.value.speeds;
    saved.Check("number of speeds", static_cast<double>(speeds.size()));
    for (std::size_t i = 0; i < speeds.size(); i += 10) {
        saved.Check("minutes at speed " + std::to_string(i), speeds[i].minutes);
    }

    const auto trim = FindTrim(airplane, 13.0);
    ASSERT_TRUE(trim) << trim.error;
    const auto pilot = MakeAirplaneAutopilot(airplane, trim.value, 13.0, [](const spark3d::flight::FlightSample& now) {
        return AirplaneTarget{now.time < 10.0 ? 100.0 : 120.0, now.time < 10.0 ? 0.0 : 90.0, 13.0, 0.0};
    });
    ASSERT_TRUE(pilot) << pilot.error;
    spark3d::flight::FlightStart start;
    start.heightM = 100.0;
    start.velocity = {13.0, 0.0, 0.0};
    start.pitchDeg = trim.value.angleOfAttackDeg;
    const auto flown = FlyAirplane(airplane, start, 30.0, trim.value, pilot.value);
    ASSERT_TRUE(flown) << flown.error;
    EXPECT_EQ(flown.value.problem, "");
    for (const double time : {5.0, 15.0, 30.0}) {
        CheckPlace(saved, flown.value.record, time);
    }
}

TEST(ReferenceResultsTest, DroneFliesToAPlace) {
    ReferenceResults saved("drone", 1.0e-4);
    MultirotorSpec frame;
    frame.motorCount = 4;
    const auto motors = PlaceMotors(frame);
    ASSERT_TRUE(motors) << motors.error;
    Multirotor drone;
    drone.motors = motors.value;
    drone.drive = Drive(4);
    drone.massKg = 1.4;
    drone.inertia = {0.013, 0.014, 0.024, 0.0};
    const auto pilot = MakeAutopilot(drone, [](const spark3d::flight::FlightSample&) { return MultirotorTarget{{30, -20, 35}, 135}; });
    ASSERT_TRUE(pilot) << pilot.error;
    spark3d::flight::FlightStart start;
    start.heightM = 20.0;
    const auto flown = FlyMultirotor(drone, start, 20.0, pilot.value);
    ASSERT_TRUE(flown) << flown.error;
    EXPECT_EQ(flown.value.problem, "");
    for (const double time : {2.0, 5.0, 20.0}) {
        CheckPlace(saved, flown.value.record, time);
    }
    saved.Check("battery used", flown.value.drive.back().usedMah);
    saved.Check("battery voltage", flown.value.drive.back().batteryVoltage);
}
#endif

} // namespace
