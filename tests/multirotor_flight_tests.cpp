#include "spark3d/aircraft/multirotor_flight.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::aircraft {
namespace {

constexpr double kGravity = 9.80665;
constexpr double kRadians = std::numbers::pi / 180.0;

/// 1.4 kg, 450 mm, four 9.4 inch propellers
Multirotor SmallDrone(int motors = 4) {
    MultirotorSpec frame;
    frame.motorCount = motors;
    Multirotor out;
    out.motors = PlaceMotors(frame).value;
    out.drive.motorCount = motors;
    out.drive.propeller.points = {{0.0, 0.11, 0.045}, {0.3, 0.085, 0.043}, {0.6, 0.04, 0.03}, {0.9, -0.01, 0.01}};
    out.massKg = 1.4;
    out.inertia = {0.013, 0.014, 0.024, 0.0};
    return out;
}

double Heading(const flight::FlightSample& at) {
    const auto nose = Rotate(at.attitude, {1, 0, 0});
    return std::atan2(-nose.y, nose.x) / kRadians;
}

double Tilt(const flight::FlightSample& at) { return std::acos(Rotate(at.attitude, {0, 0, 1}).z) / kRadians; }

kernel::Result<MultirotorFlight> FlyTo(const Multirotor& drone, const MultirotorTarget& target, double seconds,
                                       flight::FlightStart start = {.heightM = 20.0}) {
    const auto pilot = MakeAutopilot(drone, [target](const flight::FlightSample&) { return target; });
    if (!pilot) {
        return kernel::Result<MultirotorFlight>::Failure(pilot.error);
    }
    return FlyMultirotor(drone, start, seconds, pilot.value);
}

TEST(MultirotorFlightTest, HoversWithThePowerOfTheEstimate) {
    Multirotor drone = SmallDrone();
    drone.otherPowerW = 5.0;
    const auto flown = FlyTo(drone, {{0, 0, 20}, 0}, 10.0);
    ASSERT_TRUE(flown) << flown.error;
    EXPECT_EQ(flown.value.problem, "");
    for (const auto& at : flown.value.record) {
        EXPECT_NEAR(at.heightAboveGround, 20.0, 0.05);
        EXPECT_LT(Tilt(at), 0.5);
    }
    EXPECT_NEAR(static_cast<double>(flown.value.drive.size()), static_cast<double>(flown.value.record.size()), 1.0);
    const auto hover = EstimateHover(drone.drive, 1.4, 5.0);
    ASSERT_TRUE(hover) << hover.error;
    const DriveSample& last = flown.value.drive.back();
    // The air is a little thinner at 20 m
    EXPECT_NEAR(last.batteryCurrentA, hover.value.hover.batteryCurrentA, 0.01 * last.batteryCurrentA);
    EXPECT_NEAR(last.batteryVoltage, hover.value.hover.batteryVoltage, 0.02);
    for (const double turns : last.turnsPerMinute) {
        EXPECT_NEAR(turns, hover.value.hover.turnsPerMinute, 0.01 * turns);
    }
    EXPECT_NEAR(last.usedMah, last.batteryCurrentA * 10.0 / 3.6, 0.5);
}

TEST(MultirotorFlightTest, FliesToAPlaceAndTurnsItsNose) {
    for (const int motors : {4, 6, 8}) {
        const auto flown = FlyTo(SmallDrone(motors), {{30, -20, 35}, 135}, 25.0);
        ASSERT_TRUE(flown) << motors << ": " << flown.error;
        EXPECT_EQ(flown.value.problem, "") << motors;
        double fastest = 0.0;
        double highest = 0.0;
        for (const auto& at : flown.value.record) {
            fastest = std::max(fastest, std::hypot(at.velocity.x, at.velocity.y));
            highest = std::max(highest, at.position.z);
            EXPECT_LT(Tilt(at), 35.0) << motors << " at " << at.time;
        }
        EXPECT_LT(fastest, 9.0) << motors;
        EXPECT_GT(fastest, 6.0) << motors;
        EXPECT_LT(highest, 36.0) << motors;
        const auto& end = flown.value.record.back();
        EXPECT_NEAR(end.position.x, 30.0, 0.2) << motors;
        EXPECT_NEAR(end.position.y, -20.0, 0.2) << motors;
        EXPECT_NEAR(end.position.z, 35.0, 0.2) << motors;
        EXPECT_NEAR(Heading(end), 135.0, 1.0) << motors;
    }
}

TEST(MultirotorFlightTest, LeansIntoTheWind) {
    flight::FlightStart start{.heightM = 20.0};
    start.wind = {0.0, 8.0, 0.0};
    const Multirotor drone = SmallDrone();
    const auto flown = FlyTo(drone, {{0, 0, 20}, 0}, 25.0, start);
    ASSERT_TRUE(flown) << flown.error;
    const auto& end = flown.value.record.back();
    EXPECT_NEAR(std::hypot(end.position.x, end.position.y), 0.0, 0.2);
    const double drag = 0.5 * 1.2226 * 8.0 * 8.0 * drone.bodyDragMm2 * 1.0e-6;
    EXPECT_NEAR(Tilt(end), std::atan(drag / (1.4 * kGravity)) / kRadians, 0.1);
    EXPECT_LT(Rotate(end.attitude, {0, 0, 1}).y, 0.0); // Against the wind, which blows west
}

TEST(MultirotorFlightTest, BalancesAHeavySideAndFitsSmallAndLargeDrones) {
    Multirotor heavySide = SmallDrone();
    heavySide.centerOfGravity = {25.0, -15.0, -20.0};
    const auto balanced = FlyTo(heavySide, {{0, 0, 20}, 0}, 10.0);
    ASSERT_TRUE(balanced) << balanced.error;
    EXPECT_NEAR(balanced.value.record.back().position.z, 20.0, 0.1);
    EXPECT_LT(Tilt(balanced.value.record.back()), 0.5);
    const auto& turns = balanced.value.drive.back().turnsPerMinute;
    EXPECT_GT(turns[3], turns[1] * 1.05); // Front right works harder than rear left

    Multirotor racer = SmallDrone();
    MultirotorSpec small;
    small.diagonalMm = 220.0;
    small.plateDiameterMm = 60.0;
    racer.motors = PlaceMotors(small).value;
    racer.massKg = 0.6;
    racer.inertia = {0.0012, 0.0014, 0.0024, 0.0};
    racer.rotorInertiaKgM2 = 5.0e-6;
    racer.drive.motor = {2400.0, 0.06, 1.0, 35.0};
    racer.drive.propeller.diameterMm = 127.0;
    racer.drive.battery = {4, 3.7, 1300.0, 0.015, 0.8};

    Multirotor large = SmallDrone(8);
    MultirotorSpec wide;
    wide.motorCount = 8;
    wide.diagonalMm = 1100.0;
    large.motors = PlaceMotors(wide).value;
    large.massKg = 9.0;
    large.inertia = {0.45, 0.45, 0.8, 0.0};
    large.rotorInertiaKgM2 = 4.0e-4;
    large.drive.motor = {380.0, 0.08, 0.6, 30.0};
    large.drive.propeller.diameterMm = 381.0;
    large.drive.battery = {6, 3.7, 16000.0, 0.01, 0.8};

    for (const Multirotor& drone : {racer, large}) {
        const auto flown = FlyTo(drone, {{10, 5, 25}, -90}, 25.0);
        ASSERT_TRUE(flown) << drone.massKg << ": " << flown.error;
        EXPECT_EQ(flown.value.problem, "") << drone.massKg;
        const auto& end = flown.value.record.back();
        EXPECT_NEAR(end.position.x, 10.0, 0.2) << drone.massKg;
        EXPECT_NEAR(end.position.y, 5.0, 0.2) << drone.massKg;
        EXPECT_NEAR(end.position.z, 25.0, 0.2) << drone.massKg;
        EXPECT_NEAR(Heading(end), -90.0, 1.0) << drone.massKg;
        EXPECT_LT(std::abs(end.turnRate.x) + std::abs(end.turnRate.y), 0.02) << drone.massKg;
    }
}

TEST(MultirotorFlightTest, FallsWhenTheBatteryIsEmpty) {
    Multirotor drone = SmallDrone();
    const double current = EstimateHover(drone.drive, 1.4).value.hover.batteryCurrentA;
    drone.drive.battery.capacityMah = current * 5.0 / 3.6 / drone.drive.battery.usablePart; // For 5 seconds
    const auto flown = FlyTo(drone, {{0, 0, 20}, 0}, 20.0);
    ASSERT_TRUE(flown) << flown.error;
    EXPECT_NEAR(flight::SampleAt(flown.value.record, 4.8).heightAboveGround, 20.0, 0.1);
    EXPECT_LT(flight::SampleAt(flown.value.record, 6.5).heightAboveGround, 15.0);
}

TEST(MultirotorFlightTest, TurnsAgainstItsPropellers) {
    // More throttle on the clockwise propellers turns the drone the other way: to the left
    const Multirotor drone = SmallDrone();
    const double throttle = EstimateHover(drone.drive, 1.4).value.hover.throttle;
    const auto pilot = [&](const flight::FlightSample&) {
        std::vector<double> out;
        for (const auto& motor : drone.motors) {
            out.push_back(throttle + (motor.clockwise ? 0.03 : -0.03));
        }
        return out;
    };
    const auto flown = FlyMultirotor(drone, {.heightM = 50.0}, 1.0, pilot);
    ASSERT_TRUE(flown) << flown.error;
    EXPECT_GT(flown.value.record.back().turnRate.z, 0.2);
    EXPECT_LT(Tilt(flown.value.record.back()), 0.5);
}

TEST(MultirotorFlightTest, RejectsDronesThatCantFly) {
    Multirotor heavy = SmallDrone();
    heavy.massKg = 40.0;
    EXPECT_FALSE(FlyTo(heavy, {}, 1.0));
    Multirotor tips = SmallDrone();
    tips.centerOfGravity = {400.0, 0.0, 0.0};
    EXPECT_FALSE(FlyTo(tips, {}, 1.0));
    Multirotor spins = SmallDrone();
    for (auto& motor : spins.motors) {
        motor.clockwise = true;
    }
    EXPECT_FALSE(FlyTo(spins, {}, 1.0));
    Multirotor fewer = SmallDrone();
    fewer.motors.pop_back();
    EXPECT_FALSE(FlyTo(fewer, {}, 1.0));
    EXPECT_FALSE(FlyMultirotor(SmallDrone(), {.heightM = 5.0}, 1.0, {}));
    EXPECT_FALSE(MakeAutopilot(SmallDrone(), {}));
}

} // namespace
} // namespace spark3d::aircraft
