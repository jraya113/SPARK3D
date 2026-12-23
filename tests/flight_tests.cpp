#include "spark3d/flight/flight_engine.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <sstream>
#include <string>
#include <system_error>

namespace spark3d::flight {
namespace {

using kernel::Vec3;

constexpr double kDegrees = std::numbers::pi / 180.0;

/// 2 kg with nothing around it: no air forces and no ground contact.
Vehicle Block() {
    Vehicle vehicle;
    vehicle.name = "block";
    vehicle.massKg = 2.0;
    vehicle.centerOfGravity = {0.1, 0.0, 0.05};
    vehicle.inertia = {0.02, 0.03, 0.04, 0.0};
    return vehicle;
}

/// Drag of 1 square meter in every direction, in JSBSim's own language.
constexpr const char* kDrag = R"(<axis name="DRAG"><function name="aero/drag"><product>
    <property>aero/qbar-psf</property><property>metrics/Sw-sqft</property></product></function></axis>)";

void ExpectNear(const Vec3& actual, const Vec3& expected, double tolerance) {
    EXPECT_NEAR(actual.x, expected.x, tolerance);
    EXPECT_NEAR(actual.y, expected.y, tolerance);
    EXPECT_NEAR(actual.z, expected.z, tolerance);
}

FlightSample FlyFor(FlightEngine& engine, const FlightStart& start, double seconds) {
    const auto flight = Fly(engine, start, seconds);
    EXPECT_TRUE(flight) << flight.error;
    EXPECT_EQ(flight.value.problem, "");
    return flight.value.record.empty() ? FlightSample{} : flight.value.record.back();
}

TEST(FlightEngineTest, FallsAndFliesAsExpected) {
    auto engine = FlightEngine::Load(Block(), 0.001);
    ASSERT_TRUE(engine) << engine.error;
    FlightStart start;
    start.heightM = 500.0;
    start.velocity = {30.0, -10.0, 20.0};
    const auto end = FlyFor(engine.value, start, 3.0);
    EXPECT_NEAR(end.time, 3.0, 1.0e-6);
    // The turning earth moves it a few centimeters
    ExpectNear(end.position, {90.0, -30.0, 500.0 + 60.0 - 0.5 * 9.806 * 9.0}, 0.05);
    ExpectNear(end.velocity, {30.0, -10.0, 20.0 - 3.0 * 9.806}, 0.03);
    EXPECT_NEAR(end.heightAboveGround, end.position.z, 0.01);
    EXPECT_NEAR(end.massKg, 2.0, 1.0e-6);
}

TEST(FlightEngineTest, StartsInAnyAttitude) {
    auto engine = FlightEngine::Load(Block());
    ASSERT_TRUE(engine) << engine.error;
    FlightStart start;
    start.heightM = 100.0;

    start.headingDeg = 90.0; // East
    auto at = engine.value.Start(start);
    ASSERT_TRUE(at) << at.error;
    ExpectNear(at.value.position, {0, 0, 100}, 1.0e-6);
    ExpectNear(Rotate(at.value.attitude, {1, 0, 0}), {0, -1, 0}, 1.0e-6);
    ExpectNear(Rotate(at.value.attitude, {0, 1, 0}), {1, 0, 0}, 1.0e-6);

    start.headingDeg = 0.0;
    start.rollDeg = 90.0; // The left side ends up on top
    at = engine.value.Start(start);
    ASSERT_TRUE(at) << at.error;
    ExpectNear(Rotate(at.value.attitude, {0, 1, 0}), {0, 0, 1}, 1.0e-6);

    // Like a rocket on its pad, already moving
    start.rollDeg = 0.0;
    start.headingDeg = 30.0;
    start.pitchDeg = 90.0;
    start.velocity = {0, 0, 40};
    at = engine.value.Start(start);
    ASSERT_TRUE(at) << at.error;
    ExpectNear(Rotate(at.value.attitude, {1, 0, 0}), {0, 0, 1}, 1.0e-6);
    ExpectNear(at.value.velocity, {0, 0, 40}, 1.0e-6);
    EXPECT_NEAR(at.value.angleOfAttack, 0.0, 1.0e-6);
    EXPECT_NEAR(at.value.airspeed, 40.0, 1.0e-6);
}

TEST(FlightEngineTest, OutsideForcesPushAndTurn) {
    const Vehicle block = Block();
    auto engine = FlightEngine::Load(block, 0.001);
    ASSERT_TRUE(engine) << engine.error;
    FlightStart start;
    start.heightM = 100.0;
    const double weight = 2.0 * 9.806;

    // Hovering while it is pushed forward and to the left
    engine.value.SetOutsideForce({4.0, 2.0, weight}, block.centerOfGravity);
    auto end = FlyFor(engine.value, start, 1.0);
    ExpectNear(end.velocity, {2.0, 1.0, 0.0}, 0.02);
    ExpectNear(end.turnRate, {0, 0, 0}, 1.0e-3);

    // Each moment turns around its own axis, by moment / inertia
    engine.value.SetOutsideForce({}, block.centerOfGravity, {0.002, 0, 0});
    ExpectNear(FlyFor(engine.value, start, 0.5).turnRate, {0.05, 0, 0}, 1.0e-3);
    engine.value.SetOutsideForce({}, block.centerOfGravity, {0, 0.003, 0});
    ExpectNear(FlyFor(engine.value, start, 0.5).turnRate, {0, 0.05, 0}, 1.0e-3);
    engine.value.SetOutsideForce({}, block.centerOfGravity, {0, 0, 0.004});
    ExpectNear(FlyFor(engine.value, start, 0.5).turnRate, {0, 0, 0.05}, 1.0e-3);

    // Lift 10 mm ahead of the center of gravity raises the nose, which is a negative turn around Y
    engine.value.SetOutsideForce({0, 0, 1.0}, {0.11, 0, 0.05});
    ExpectNear(FlyFor(engine.value, start, 0.1).turnRate, {0, -0.01 / 0.03 * 0.1, 0}, 1.0e-3);
    // On the left it rolls to the right
    engine.value.SetOutsideForce({0, 0, 1.0}, {0.1, 0.01, 0.05});
    ExpectNear(FlyFor(engine.value, start, 0.1).turnRate, {0.01 / 0.02 * 0.1, 0, 0}, 1.0e-3);
}

TEST(FlightEngineTest, PointMassesMoveTheCenterOfGravity) {
    Vehicle vehicle = Block();
    vehicle.pointMasses = {{1.0, vehicle.centerOfGravity}, {0.0, {}}};
    auto engine = FlightEngine::Load(vehicle, 0.001);
    ASSERT_TRUE(engine) << engine.error;
    FlightStart start;
    start.heightM = 100.0;
    EXPECT_NEAR(FlyFor(engine.value, start, 0.1).massKg, 3.0, 1.0e-6);

    // 2 kg at 100 mm and 2 kg at -100 mm balance at 0
    ASSERT_TRUE(engine.value.SetPointMass(0, {2.0, {-0.1, 0.0, 0.05}}));
    engine.value.SetOutsideForce({0, 0, 4.0 * 9.806}, {0.0, 0.0, 0.05});
    const auto end = FlyFor(engine.value, start, 0.5);
    EXPECT_NEAR(end.massKg, 4.0, 1.0e-6);
    ExpectNear(end.turnRate, {0, 0, 0}, 1.0e-3);
    EXPECT_NEAR(end.velocity.z, 0.0, 0.02);
    EXPECT_FALSE(engine.value.SetPointMass(2, {}));
}

TEST(FlightEngineTest, WindBlowsItAway) {
    Vehicle vehicle = Block();
    vehicle.aerodynamicCenter = vehicle.centerOfGravity;
    vehicle.aerodynamics = kDrag;
    auto engine = FlightEngine::Load(vehicle);
    ASSERT_TRUE(engine) << engine.error;
    FlightStart start;
    start.heightM = 300.0;
    start.wind = {-3.0, 4.0, 0.0};
    const auto at = engine.value.Start(start);
    ASSERT_TRUE(at) << at.error;
    EXPECT_NEAR(at.value.airspeed, 5.0, 0.01);
    ExpectNear(at.value.velocity, {0, 0, 0}, 1.0e-3);

    // Falls at its final speed, where drag equals weight, and drifts with the wind
    const auto end = FlyFor(engine.value, start, 10.0);
    EXPECT_NEAR(end.velocity.x, -3.0, 0.05);
    EXPECT_NEAR(end.velocity.y, 4.0, 0.05);
    EXPECT_NEAR(-end.velocity.z, std::sqrt(2.0 * 2.0 * 9.806 / 1.2), 0.15);

    // The wind can change on the way
    const auto turned = Fly(engine.value, start, 10.0, 0.1, [](FlightEngine& steered, const FlightSample& now) {
        if (now.time > 5.0) {
            steered.SetWind({6.0, 0.0, 0.0});
        }
        return true;
    });
    ASSERT_TRUE(turned) << turned.error;
    EXPECT_NEAR(turned.value.record.back().velocity.x, 6.0, 0.1);
}

TEST(FlightEngineTest, PropertiesSteer) {
    Vehicle vehicle = Block();
    vehicle.aerodynamics = R"(<axis name="PITCH"><function name="aero/pitch"><product>
        <value>0.01</value><property>fcs/elevator-pos-rad</property></product></function></axis>)";
    vehicle.flightControl = R"(<channel name="Pitch"><pure_gain name="fcs/elevator-gain">
        <input>fcs/elevator-cmd-norm</input><gain>0.5</gain><output>fcs/elevator-pos-rad</output></pure_gain></channel>)";
    auto engine = FlightEngine::Load(vehicle);
    ASSERT_TRUE(engine) << engine.error;
    FlightStart start;
    start.heightM = 100.0;
    ASSERT_TRUE(engine.value.Start(start));
    EXPECT_TRUE(engine.value.SetProperty("fcs/elevator-cmd-norm", 1.0));
    for (int i = 0; i < 100; ++i) {
        ASSERT_TRUE(engine.value.Step());
    }
    EXPECT_NEAR(engine.value.Property("fcs/elevator-pos-rad").value, 0.5, 1.0e-9);
    EXPECT_LT(engine.value.Step().value.turnRate.y, -1.0e-3); // Nose up in JSBSim is a positive moment
    EXPECT_FALSE(engine.value.SetProperty("fcs/no-such-thing", 1.0));
    EXPECT_FALSE(engine.value.Property("fcs/no-such-thing"));
}

TEST(FlightEngineTest, FliesAgainWithTheSameResult) {
    Vehicle vehicle = Block();
    vehicle.aerodynamics = kDrag;
    auto engine = FlightEngine::Load(vehicle);
    ASSERT_TRUE(engine) << engine.error;
    FlightStart start;
    start.heightM = 200.0;
    start.velocity = {20.0, 3.0, 5.0};
    start.groundHeightM = 1500.0;
    const auto first = FlyFor(engine.value, start, 2.0);
    FlightStart other;
    other.heightM = 50.0;
    other.pitchDeg = 70.0;
    FlyFor(engine.value, other, 1.0);
    const auto second = FlyFor(engine.value, start, 2.0);
    ExpectNear(second.position, first.position, 1.0e-6);
    ExpectNear(second.turnRate, first.turnRate, 1.0e-6);
    EXPECT_NEAR(first.heightAboveGround, first.position.z, 0.01);
}

TEST(FlightEngineTest, ReportsWhatIsWrong) {
    std::ostringstream console;
    auto* before = std::cout.rdbuf(console.rdbuf());
    Vehicle broken = Block();
    broken.aerodynamics = "<axis name=\"DRAG\"><function><product><property>";
    const auto unreadable = FlightEngine::Load(broken);
    broken.aerodynamics.clear();
    broken.propulsion = R"(<engine file="missing"><thruster file="missing"/></engine>)";
    const auto missing = FlightEngine::Load(broken);
    std::cout.rdbuf(before);
    EXPECT_FALSE(unreadable);
    EXPECT_NE(unreadable.error.find("block"), std::string::npos) << unreadable.error;
    EXPECT_FALSE(missing);
    EXPECT_NE(missing.error.find("missing"), std::string::npos) << missing.error;
    EXPECT_EQ(console.str(), "");

    const auto fails = [](auto change) {
        Vehicle vehicle = Block();
        change(vehicle);
        return !FlightEngine::Load(vehicle);
    };
    EXPECT_TRUE(fails([](Vehicle& v) { v.massKg = 0.0; }));
    EXPECT_TRUE(fails([](Vehicle& v) { v.inertia.yy = 0.0; }));
    EXPECT_TRUE(fails([](Vehicle& v) { v.inertia.xz = 1.0; }));
    EXPECT_TRUE(fails([](Vehicle& v) { v.wingAreaM2 = std::numeric_limits<double>::quiet_NaN(); }));
    EXPECT_TRUE(fails([](Vehicle& v) { v.pointMasses = {{-1.0, {}}}; }));
    EXPECT_TRUE(fails([](Vehicle& v) { v.engineFiles["../escape"] = "<x/>"; }));
    EXPECT_FALSE(FlightEngine::Load(Block(), 0.0));

    FlightEngine empty;
    EXPECT_FALSE(empty.Start({}));
    EXPECT_FALSE(empty.Step());
    auto engine = FlightEngine::Load(Block());
    ASSERT_TRUE(engine);
    EXPECT_FALSE(engine.value.Step()); // Not started
    FlightStart start;
    start.heightM = -1.0;
    EXPECT_FALSE(engine.value.Start(start));
    start.heightM = 1.0;
    start.pitchDeg = 91.0;
    EXPECT_FALSE(engine.value.Start(start));
}

/// Gives this program a temporary folder of its own, because other tests that run at the same time share the usual one.
class OwnTemporaryFolder {
public:
    OwnTemporaryFolder() {
        old_ = Get();
        path = std::filesystem::temp_directory_path() / ("spark3d-own-" + std::to_string(std::random_device()()));
        std::filesystem::create_directories(path);
        Set(path.string());
    }
    ~OwnTemporaryFolder() {
        Set(old_);
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    OwnTemporaryFolder(const OwnTemporaryFolder&) = delete;
    OwnTemporaryFolder& operator=(const OwnTemporaryFolder&) = delete;

    std::filesystem::path path;

private:
#ifdef _WIN32
    static constexpr const char* kName = "TMP";
    static std::string Get() {
        char* value = nullptr;
        std::size_t size = 0;
        const bool found = _dupenv_s(&value, &size, kName) == 0 && value != nullptr;
        const std::string text = found ? value : "";
        std::free(value);
        return text;
    }
    static void Set(const std::string& value) { _putenv_s(kName, value.c_str()); } // An empty value removes it.
#else
    static constexpr const char* kName = "TMPDIR";
    static std::string Get() {
        const char* value = std::getenv(kName);
        return value ? value : "";
    }
    static void Set(const std::string& value) {
        if (value.empty()) {
            unsetenv(kName);
        } else {
            setenv(kName, value.c_str(), 1);
        }
    }
#endif
    std::string old_;
};

TEST(FlightEngineTest, LeavesNoFilesBehind) {
    const OwnTemporaryFolder folder;
    ASSERT_TRUE(std::filesystem::equivalent(std::filesystem::temp_directory_path(), folder.path));
    EXPECT_TRUE(FlightEngine::Load(Block()));
    EXPECT_TRUE(std::filesystem::is_empty(folder.path));
}

TEST(FlightRecordTest, FillsInBetweenSamples) {
    FlightSample a;
    a.time = 1.0;
    a.position = {0, 0, 10};
    FlightSample b;
    b.time = 3.0;
    b.position = {4, 0, 20};
    b.attitude = {std::cos(45 * kDegrees), 0, 0, std::sin(45 * kDegrees)}; // 90 degrees to the left
    const FlightRecord record{a, b};
    const auto middle = SampleAt(record, 1.5);
    ExpectNear(middle.position, {1, 0, 12.5}, 1.0e-9);
    ExpectNear(Rotate(middle.attitude, {1, 0, 0}), {std::cos(22.5 * kDegrees), std::sin(22.5 * kDegrees), 0}, 1.0e-9);
    EXPECT_EQ(SampleAt(record, 0.0).position.z, 10.0);
    EXPECT_EQ(SampleAt(record, 9.0).position.z, 20.0);

    // The same attitude written with the other sign must not turn the long way round
    FlightRecord flipped{a, b};
    flipped[1].attitude = {-b.attitude.w, 0, 0, -b.attitude.z};
    ExpectNear(Rotate(SampleAt(flipped, 2.0).attitude, {1, 0, 0}),
               {std::cos(45 * kDegrees), std::sin(45 * kDegrees), 0}, 1.0e-9);
}

} // namespace
} // namespace spark3d::flight
