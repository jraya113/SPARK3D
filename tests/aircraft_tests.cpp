#include "spark3d/aircraft/airfoil.hpp"
#include "spark3d/aircraft/battery_types.hpp"
#include "spark3d/aircraft/bought_drive.hpp"
#include "spark3d/aircraft/electric_drive.hpp"
#include "spark3d/aircraft/multirotor.hpp"
#include "spark3d/aircraft/propeller_estimate.hpp"
#include "spark3d/aircraft/stall.hpp"
#include "spark3d/aircraft/wing.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <sstream>

namespace spark3d::aircraft {
namespace {

using kernel::KernelAdapter;

Airfoil Naca(const char* digits) {
    const auto airfoil = NacaAirfoil(digits);
    EXPECT_TRUE(airfoil) << airfoil.error;
    return airfoil.value;
}

WingStation Station(double span, double chord, double leadingEdge, double twist, double dihedral, const char* digits) {
    return {span, chord, leadingEdge, twist, dihedral, Naca(digits)};
}

/// A model airplane that flow5 and AVL analyzed too.
WingSpec ModelWing() {
    WingSpec wing;
    wing.stations = {Station(0, 250, 0, 0, 3.5, "2413"), Station(750, 200, 30, -2.5, 7.5, "2413"),
                     Station(1470, 130, 65, -3.5, 0, "2413")};
    return wing;
}

WingSpec ModelTail() {
    WingSpec tail;
    tail.stations = {Station(0, 130, 0, 0, 0, "0009"), Station(247, 110, 10, 0, 0, "0009")};
    tail.rootLeadingEdge = {870, 0, 210};
    tail.incidenceDeg = -2.5;
    return tail;
}

/// The motor and propeller of JSBSim's F450 sample drone. Only the first propeller values are used.
ElectricDrive SmallDrone() {
    ElectricDrive drive;
    drive.motor = {960.0, 0.117, 0.45, 20.0};
    drive.propeller = {
        9.4 * 25.4,
        {{0.0, 0.1288, 0.0666}, {0.2504, 0.1015, 0.0520}, {0.5004, 0.0538, 0.0358}, {0.7291, -0.0001, 0.0061}}};
    drive.battery = {4, 14.63 / 4, 5000.0, 0.0, 0.8};
    return drive;
}

TEST(AirfoilTest, NacaDigitsGiveThicknessAndCamber) {
    const Airfoil airfoil = Naca("2412");
    EXPECT_EQ(airfoil.name, "NACA 2412");
    EXPECT_NEAR(MaxThickness(airfoil), 0.12, 0.002);
    // The published ordinates at 30 % of the chord are 7.88 % and -4.12 %.
    double top = 0.0;
    double bottom = 0.0;
    for (const auto& at : airfoil.points) {
        top = std::max(top, at.v);
        bottom = std::min(bottom, at.v);
    }
    EXPECT_NEAR(top, 0.0788, 0.001);
    EXPECT_NEAR(bottom, -0.0423, 0.001);
    EXPECT_NEAR(airfoil.points.front().u, 1.0, 1.0e-9);
    EXPECT_NEAR(airfoil.points.back().u, 1.0, 1.0e-9);
}

TEST(AirfoilTest, RejectsWrongNacaDigits) {
    for (const char* digits : {"", "241", "24120", "24a2", "2400", "2012", "0412"}) {
        EXPECT_FALSE(NacaAirfoil(digits)) << digits;
    }
}

TEST(AirfoilTest, ReadsBothFileLayouts) {
    const Airfoil source = Naca("4415");
    const std::size_t side = source.points.size() / 2 + 1;
    std::ostringstream selig;
    selig.precision(10);
    selig << "NACA 4415\r\n";
    for (const auto& at : source.points) {
        selig << "  " << at.u << "  " << at.v << "\r\n";
    }
    std::ostringstream lednicer;
    lednicer.precision(10);
    lednicer << "NACA 4415\n " << side << ". " << side << ".\n\n";
    for (std::size_t i = side; i-- > 0;) {
        lednicer << source.points[i].u << " " << source.points[i].v << "\n";
    }
    lednicer << "\n";
    for (std::size_t i = side - 1; i < source.points.size(); ++i) {
        lednicer << source.points[i].u << " " << source.points[i].v << "\n";
    }
    for (const auto& text : {selig.str(), lednicer.str()}) {
        const auto read = ReadAirfoil(text);
        ASSERT_TRUE(read) << read.error;
        EXPECT_EQ(read.value.name, "NACA 4415");
        EXPECT_EQ(read.value.points.size(), source.points.size());
        EXPECT_NEAR(MaxThickness(read.value), MaxThickness(source), 1.0e-3);
        EXPECT_GT(read.value.points[side / 2].v, 0.0); // The top comes first
    }
}

TEST(AirfoilTest, RejectsBrokenFiles) {
    EXPECT_FALSE(ReadAirfoil(""));
    EXPECT_FALSE(ReadAirfoil("name\n1 0\n0 0\n1 0\n"));
    std::string text = "name\n";
    for (int i = 0; i < 20; ++i) {
        text += std::to_string(i / 19.0) + " 0\n";
    }
    EXPECT_FALSE(ReadAirfoil(text));                             // Encloses nothing
    EXPECT_FALSE(ReadAirfoil("name\n12 12\n" + text.substr(5))); // Wrong count
    EXPECT_FALSE(ReadAirfoil(text + "hello\n"));
    EXPECT_FALSE(ReadAirfoil(text + "nan 0\n"));
}

TEST(WingTest, MeasuresAStraightTaperedWing) {
    WingSpec wing;
    wing.stations = {Station(0, 300, 0, 0, 0, "2412"), Station(1000, 150, 50, 0, 0, "2412")};
    const auto figures = MeasureWing(wing);
    ASSERT_TRUE(figures) << figures.error;
    EXPECT_NEAR(figures.value.areaMm2, 450000.0, 1.0e-6);
    EXPECT_NEAR(figures.value.spanMm, 2000.0, 1.0e-9);
    EXPECT_NEAR(figures.value.aspectRatio, 8.8889, 1.0e-4);
    // Textbook formula: 2/3 * root * (1 + t + t^2) / (1 + t) with t = tip / root
    EXPECT_NEAR(figures.value.meanChordMm, 233.3333, 1.0e-3);
    wing.mirrored = false;
    EXPECT_NEAR(MeasureWing(wing).value.areaMm2, 225000.0, 1.0e-6);
}

TEST(WingTest, FiguresMatchFlow5) {
    const auto figures = MeasureWing(ModelWing());
    ASSERT_TRUE(figures) << figures.error;
    EXPECT_NEAR(figures.value.areaMm2 / 1.0e6, 0.572438, 1.0e-3);
    EXPECT_NEAR(figures.value.spanMm, 2924.88, 0.1);
    EXPECT_NEAR(figures.value.meanChordMm, 201.777, 0.5);
}

TEST(WingTest, SolidHasTheRightSizeAndVolume) {
    WingSpec wing;
    wing.stations = {Station(0, 200, 0, 0, 0, "0012"), Station(500, 200, 0, 0, 0, "0012")};
    wing.trailingEdgeMm = 0.5;
    const auto solid = MakeWing(wing);
    ASSERT_TRUE(solid) << solid.error;
    const auto report = KernelAdapter::Validate(solid.value);
    EXPECT_TRUE(report.isValid) << report.message;
    EXPECT_EQ(report.solidCount, 1);
    // The section of a NACA four-digit airfoil has 0.685 * thickness * chord^2, and the open
    // trailing edge adds half its thickness times the chord.
    const double section = 0.685 * 0.12 * 200.0 * 200.0 + 0.5 * 0.5 * 200.0;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, section * 1000.0, section * 10.0);
    const auto box = KernelAdapter::ComputeBoundingBox(solid.value).value;
    EXPECT_NEAR(box.SizeY(), 1000.0, 0.5);
    EXPECT_NEAR(box.SizeX(), 200.0, 0.5);
    EXPECT_NEAR(box.SizeZ(), 24.5, 0.5);
}

TEST(WingTest, DihedralTwistAndIncidenceMoveTheSolid) {
    const auto solid = MakeWing(ModelWing());
    ASSERT_TRUE(solid) << solid.error;
    EXPECT_TRUE(KernelAdapter::Validate(solid.value).isValid);
    const auto box = KernelAdapter::ComputeBoundingBox(solid.value).value;
    EXPECT_NEAR(box.min.y, -box.max.y, 0.01);
    EXPECT_GT(box.max.z, 139.0); // 45.8 mm + 94.0 mm at the tip

    WingSpec wing;
    wing.stations = {Station(0, 200, 0, 0, 0, "0012"), Station(500, 200, 0, 0, 0, "0012")};
    wing.incidenceDeg = 5.0;
    const auto tilted = MakeWing(wing);
    ASSERT_TRUE(tilted) << tilted.error;
    // Nose up around the quarter chord, 50 mm behind the leading edge. The lowest point is on the
    // rounded lower side, not at the trailing edge. Opening the trailing edge thickens the airfoil too.
    const double tilt = 5.0 * std::numbers::pi / 180.0;
    double lowest = 0.0;
    for (double x = 0.0; x <= 1.0; x += 0.001) {
        const double half =
            0.6 * (0.2969 * std::sqrt(x) - 0.1260 * x - 0.3516 * x * x + 0.2843 * x * x * x - 0.1036 * x * x * x * x);
        lowest = std::min(lowest, -(200.0 * half + 0.5 * wing.trailingEdgeMm * x) * std::cos(tilt) -
                                      (200.0 * x - 50.0) * std::sin(tilt));
    }
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(tilted.value).value.min.z, lowest, 0.02);
}

TEST(WingTest, FinStandsUpright) {
    WingSpec fin;
    fin.fin = true;
    fin.rootLeadingEdge = {830, 0, 10};
    fin.stations = {Station(0, 190, 0, 0, 0, "0009"), Station(170, 90, 80, 0, 0, "0009")};
    const auto solid = MakeWing(fin);
    ASSERT_TRUE(solid) << solid.error;
    const auto box = KernelAdapter::ComputeBoundingBox(solid.value).value;
    EXPECT_NEAR(box.min.z, 10.0, 0.1);
    EXPECT_NEAR(box.max.z, 180.0, 0.1);
    EXPECT_NEAR(box.min.y, -box.max.y, 0.1);
    EXPECT_NEAR(MeasureWing(fin).value.areaMm2, 23800.0, 1.0e-6);
}

TEST(WingTest, RejectsImpossibleWings) {
    EXPECT_FALSE(MakeWing({}));
    const auto broken = [](auto change) {
        WingSpec wing = ModelWing();
        change(wing);
        return !MakeWing(wing) && !MeasureWing(wing);
    };
    EXPECT_TRUE(broken([](WingSpec& w) { w.stations.resize(1); }));
    EXPECT_TRUE(broken([](WingSpec& w) { w.stations[0].spanMm = 10; }));
    EXPECT_TRUE(broken([](WingSpec& w) { w.stations[1].spanMm = 1470; }));
    EXPECT_TRUE(broken([](WingSpec& w) { w.stations[2].chordMm = 0; }));
    EXPECT_TRUE(broken([](WingSpec& w) { w.stations[2].chordMm = std::numeric_limits<double>::quiet_NaN(); }));
    EXPECT_TRUE(broken([](WingSpec& w) { w.stations[1].airfoil = {}; }));
    EXPECT_TRUE(broken([](WingSpec& w) { w.stations[1].dihedralDeg = 90; }));
    EXPECT_TRUE(broken([](WingSpec& w) { w.trailingEdgeMm = 30; }));
}

TEST(WingTest, BalanceAgreesWithFlow5AndAvl) {
    // flow5 puts the neutral point at 117.1 mm and AVL at 120.7 mm.
    const auto balance = EstimateBalance(ModelWing(), ModelTail(), 85.57);
    ASSERT_TRUE(balance) << balance.error;
    EXPECT_NEAR(balance.value.neutralPointMm, 119.0, 8.0);
    EXPECT_NEAR(balance.value.staticMargin, 0.165, 0.04);
    EXPECT_LT(EstimateBalance(ModelWing(), ModelTail(), 135.0).value.staticMargin, 0.0);
    EXPECT_FALSE(EstimateBalance(ModelTail(), ModelWing(), 0.0));
}

TEST(MultirotorTest, PlacesMotorsInPairs) {
    MultirotorSpec spec;
    const auto motors = PlaceMotors(spec);
    ASSERT_TRUE(motors) << motors.error;
    ASSERT_EQ(motors.value.size(), 4U);
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_NEAR(std::hypot(motors.value[i].at.x, motors.value[i].at.y), 225.0, 1.0e-9);
        EXPECT_NE(motors.value[i].clockwise, motors.value[(i + 1) % 4].clockwise);
    }
    EXPECT_NEAR(motors.value[0].at.x, motors.value[0].at.y, 1.0e-9); // Between two arms
    spec.motorInFront = true;
    EXPECT_NEAR(PlaceMotors(spec).value[0].at.y, 0.0, 1.0e-9);
}

TEST(MultirotorTest, LargestPropellerLeavesTheGap) {
    MultirotorSpec spec;
    EXPECT_NEAR(LargestPropellerMm(spec, 10.0).value, 450.0 / std::numbers::sqrt2 - 10.0, 1.0e-9);
    spec.motorCount = 6;
    EXPECT_NEAR(LargestPropellerMm(spec, 10.0).value, 215.0, 1.0e-9);
    EXPECT_FALSE(LargestPropellerMm(spec, 300.0));
}

TEST(MultirotorTest, FrameIsOneDrilledSolid) {
    for (const int count : {4, 6, 8}) {
        MultirotorSpec spec;
        spec.motorCount = count;
        const auto frame = MakeMultirotorFrame(spec);
        ASSERT_TRUE(frame) << count << ": " << frame.error;
        const auto report = KernelAdapter::Validate(frame.value);
        EXPECT_TRUE(report.isValid) << report.message;
        EXPECT_EQ(report.solidCount, 1);
        const auto edges = KernelAdapter::EnumerateEdges(frame.value);
        const auto screws = std::count_if(edges.begin(), edges.end(), [](const auto& edge) {
            return edge.curveType == kernel::EdgeCurveType::Circle && edge.closed &&
                   std::abs(edge.radius - 1.6) < 1.0e-6;
        });
        EXPECT_EQ(screws, 2 * 4 * count); // Both ends of each hole
        const auto box = KernelAdapter::ComputeBoundingBox(frame.value).value;
        EXPECT_NEAR(box.min.z, -6.0, 0.01);
        EXPECT_NEAR(box.max.z, 3.0, 0.01);
    }
}

TEST(MultirotorTest, RejectsImpossibleFrames) {
    const auto broken = [](auto change) {
        MultirotorSpec spec;
        change(spec);
        return !MakeMultirotorFrame(spec);
    };
    EXPECT_TRUE(broken([](MultirotorSpec& s) { s.motorCount = 5; }));
    EXPECT_TRUE(broken([](MultirotorSpec& s) { s.motorCount = 0; }));
    EXPECT_TRUE(broken([](MultirotorSpec& s) { s.armWidthMm = 0; }));
    EXPECT_TRUE(broken([](MultirotorSpec& s) { s.plateDiameterMm = 440; }));
    EXPECT_TRUE(broken([](MultirotorSpec& s) { s.motorHoleCircleMm = 26; }));
    EXPECT_TRUE(broken([](MultirotorSpec& s) { s.shaftHoleDiameterMm = 14; }));
}

TEST(ElectricDriveTest, HoverMatchesJsbSim) {
    // JSBSim held a drone of 1.4 kg with this drive at 0.407 throttle, 4910 turns per minute,
    // 7.2 A per motor and 138 W.
    const auto hover = EstimateHover(SmallDrone(), 1.4);
    ASSERT_TRUE(hover) << hover.error;
    EXPECT_NEAR(hover.value.hover.thrustN, 1.4 * 9.80665, 1.0e-3);
    EXPECT_NEAR(hover.value.hover.throttle, 0.407, 0.01);
    EXPECT_NEAR(hover.value.hover.turnsPerMinute, 4910.0, 40.0);
    EXPECT_NEAR(hover.value.hover.motorCurrentA, 7.2, 0.2);
    EXPECT_NEAR(hover.value.hover.shaftPowerW, 138.0, 4.0);
    EXPECT_GT(hover.value.thrustToWeight, 2.0);
    // 4 Ah at 4 motors * 7.2 A * 0.407
    EXPECT_NEAR(hover.value.minutes, 20.5, 1.0);
}

TEST(ElectricDriveTest, EnergyIsNotCreated) {
    ElectricDrive drive = SmallDrone();
    drive.battery.resistanceOhm = 0.02;
    for (const double throttle : {0.2, 0.5, 1.0}) {
        const auto state = RunDrive(drive, throttle);
        ASSERT_TRUE(state) << state.error;
        const double fromBattery = state.value.batteryVoltage * state.value.batteryCurrentA;
        EXPECT_LT(state.value.shaftPowerW, fromBattery);
        EXPECT_GT(state.value.shaftPowerW, 0.4 * fromBattery);
        // What the battery gives is what the propellers take and what the motors turn into heat.
        const double i = state.value.motorCurrentA;
        const double heat = 4.0 * (i * i * 0.117 + 0.45 * state.value.turnsPerMinute / 960.0);
        EXPECT_NEAR(fromBattery, state.value.shaftPowerW + heat, 0.01 * fromBattery);
    }
}

TEST(ElectricDriveTest, LoadSpeedAndBatteryActAsExpected) {
    ElectricDrive drive = SmallDrone();
    EXPECT_DOUBLE_EQ(RunDrive(drive, 0.0).value.thrustN, 0.0);
    EXPECT_LT(RunDrive(drive, 0.5, 10.0).value.thrustN, RunDrive(drive, 0.5).value.thrustN);
    const double strong = RunDrive(drive, 1.0).value.thrustN;
    const double minutes = EstimateHover(drive, 1.4).value.minutes;
    drive.battery.resistanceOhm = 0.03;
    const auto weak = RunDrive(drive, 1.0).value;
    EXPECT_LT(weak.thrustN, strong);
    EXPECT_LT(weak.batteryVoltage, 14.63);
    EXPECT_TRUE(weak.motorOverloaded); // More than 20 A
    EXPECT_LT(EstimateHover(drive, 1.4, 20.0).value.minutes, minutes);
    EXPECT_LT(EstimateHover(drive, 2.0).value.minutes, minutes);
}

TEST(ElectricDriveTest, RejectsWhatCannotFly) {
    EXPECT_FALSE(EstimateHover(SmallDrone(), 50.0));
    EXPECT_FALSE(EstimateHover(SmallDrone(), 0.0));
    EXPECT_FALSE(RunDrive(SmallDrone(), 1.5));
    EXPECT_FALSE(RunDrive(SmallDrone(), 0.5, -1.0));
    const auto broken = [](auto change) {
        ElectricDrive drive = SmallDrone();
        change(drive);
        return !RunDrive(drive, 0.5);
    };
    EXPECT_TRUE(broken([](ElectricDrive& d) { d.motorCount = 0; }));
    EXPECT_TRUE(broken([](ElectricDrive& d) { d.motor.resistanceOhm = 0; }));
    EXPECT_TRUE(broken([](ElectricDrive& d) { d.battery.usablePart = 2; }));
    EXPECT_TRUE(broken([](ElectricDrive& d) { d.propeller.points.clear(); }));
    EXPECT_TRUE(broken([](ElectricDrive& d) { std::swap(d.propeller.points[1], d.propeller.points[2]); }));
}

TEST(ElectricDriveTest, OtherPowerEmptiesTheBattery) {
    const auto alone = EstimateHover(SmallDrone(), 1.5, 0.0);
    const auto camera = EstimateHover(SmallDrone(), 1.5, 20.0);
    ASSERT_TRUE(alone) << alone.error;
    ASSERT_TRUE(camera) << camera.error;
    const double power = alone.value.hover.batteryCurrentA * 14.63;
    EXPECT_NEAR(camera.value.minutes / alone.value.minutes, power / (power + 20.0), 0.02);
}

TEST(BatteryTypesTest, LiIonIsLightAndLiPoStrong) {
    for (const auto& battery : BatteryChemistries()) {
        EXPECT_EQ(BatteryTypeNamed(battery.name), battery.type);
        EXPECT_EQ(ChemistryOf(battery.type).name, battery.name);
    }
    EXPECT_FALSE(BatteryTypeNamed("Lead"));
    const auto& lipo = ChemistryOf(BatteryType::LiPo);
    const auto& liIon = ChemistryOf(BatteryType::LiIon);
    EXPECT_GT(liIon.wattHoursPerKg, 1.4 * lipo.wattHoursPerKg);
    EXPECT_GT(liIon.ohmMah, 3.0 * lipo.ohmMah);
    EXPECT_GT(liIon.usablePart, lipo.usablePart);
}

TEST(PropellerEstimateTest, IsInTheUsualRange) {
    // A common 10x5 propeller gives about 0.11 and takes about 0.04 at a standstill.
    const auto made = EstimatePropeller(254.0, 127.0, 2);
    ASSERT_TRUE(made) << made.error;
    const auto& points = made.value.points;
    EXPECT_NEAR(points.front().thrustCoefficient, 0.107, 0.015);
    EXPECT_NEAR(points.front().powerCoefficient, 0.042, 0.008);
    for (std::size_t i = 1; i < points.size(); ++i) {
        EXPECT_GT(points[i].advanceRatio, points[i - 1].advanceRatio);
        EXPECT_LT(points[i].thrustCoefficient * points[i].advanceRatio, 0.87 * std::max(points[i].powerCoefficient, 1.0e-3))
            << "no propeller gives more than it takes";
    }
}

TEST(PropellerEstimateTest, PitchAndBladesMakeADifference) {
    const auto make = [](double pitch, int blades) { return EstimatePropeller(7.0 * 25.4, pitch * 25.4, blades).value; };
    const auto flat = make(3.5, 3);
    const auto steep = make(4.0, 3);
    const auto two = make(3.5, 2);
    EXPECT_EQ(flat.pitchMm, 3.5 * 25.4);
    EXPECT_EQ(flat.blades, 3);
    EXPECT_GT(steep.points.front().thrustCoefficient, 1.03 * flat.points.front().thrustCoefficient);
    EXPECT_GT(steep.points.front().powerCoefficient, 1.05 * flat.points.front().powerCoefficient);
    EXPECT_GT(steep.points.back().advanceRatio, flat.points.back().advanceRatio); // It pulls up to a higher speed
    EXPECT_GT(flat.points.front().thrustCoefficient, 1.2 * two.points.front().thrustCoefficient);
    EXPECT_LT(flat.points.front().thrustCoefficient, 1.5 * two.points.front().thrustCoefficient);
}

TEST(PropellerEstimateTest, RefusesImpossibleShapes) {
    EXPECT_FALSE(EstimatePropeller(0.0, 100.0, 2));
    EXPECT_FALSE(EstimatePropeller(254.0, 20.0, 2));
    EXPECT_FALSE(EstimatePropeller(254.0, 500.0, 2));
    EXPECT_FALSE(EstimatePropeller(254.0, 120.0, 1));
    EXPECT_FALSE(EstimatePropeller(254.0, 120.0, 9));
    EXPECT_FALSE(EstimatePropeller(std::numeric_limits<double>::quiet_NaN(), 120.0, 2));
}

TEST(StallTest, LiftsWhatTheAirfoilAllows) {
    const auto shape = ShapeOf(Naca("2412"));
    EXPECT_NEAR(shape.thickness, 0.12, 0.002);
    EXPECT_NEAR(shape.camber, 0.02, 0.001);
    EXPECT_NEAR(LargestLift(shape, 200000.0), 1.23, 0.1);
    EXPECT_GT(LargestLift(shape, 1.0e6), LargestLift(shape, 1.0e5));
    EXPECT_GT(LargestLift(ShapeOf(Naca("4412")), 2.0e5), LargestLift(ShapeOf(Naca("0012")), 2.0e5));
}

TEST(StallTest, CarriesTheWeightAndGrowsWithItsRoot) {
    const WingSpec wing = ModelWing();
    const auto light = EstimateStall(wing, 2.4);
    ASSERT_TRUE(light) << light.error;
    const double area = MeasureWing(wing).value.areaMm2 * 1.0e-6;
    EXPECT_NEAR(0.5 * 1.225 * std::pow(light.value.speedMs, 2) * area * light.value.liftCoefficient, 2.4 * 9.80665, 0.05);
    EXPECT_GT(light.value.liftCoefficient, 0.8);
    EXPECT_LT(light.value.liftCoefficient, 1.4);
    const auto heavy = EstimateStall(wing, 4.0 * 2.4);
    ASSERT_TRUE(heavy) << heavy.error;
    EXPECT_NEAR(heavy.value.speedMs, 2.0 * light.value.speedMs, 0.15 * light.value.speedMs);
    EXPECT_FALSE(EstimateStall(wing, 0.0));
}

} // namespace
TEST(BoughtDriveTest, EveryPartGivesADriveThatRuns) {
    namespace hobby = spark3d::hobby;
    for (const auto& pack : hobby::Batteries()) {
        const auto battery = BatteryFrom(pack, 4);
        EXPECT_EQ(battery.cells, IsBareCell(pack) ? 4 : pack.series) << pack.product.model;
        EXPECT_EQ(ChemistryOf(battery.type).name, hobby::ChemistryName(pack.chemistry));
        EXPECT_GT(battery.resistanceOhm, 0.001) << pack.product.model;
        EXPECT_LT(battery.resistanceOhm, 0.2) << pack.product.model;
    }
    const auto& pack = hobby::Batteries().front();
    for (const auto& bought : hobby::Motors()) {
        ElectricDrive drive;
        drive.motor = MotorFrom(bought, {960.0, 0.1, 0.5, 20.0});
        drive.battery = BatteryFrom(pack, 3);
        const auto& propeller = hobby::Propellers().front();
        const auto estimate = EstimatePropeller(25.4 * propeller.diameterIn, 25.4 * propeller.pitchIn, propeller.blades);
        ASSERT_TRUE(estimate) << estimate.error;
        drive.propeller = estimate.value;
        const auto state = RunDrive(drive, 1.0);
        ASSERT_TRUE(state) << bought.product.model << ": " << state.error;
        EXPECT_GT(state.value.thrustN, 0.0) << bought.product.model;
    }
}

TEST(BoughtDriveTest, BareCellsBecomeAPackAndUnknownValuesStay) {
    namespace hobby = spark3d::hobby;
    const hobby::Battery cell{{"A", "B", "", 70, ""}, hobby::Chemistry::LiIon, 1, 1, 4500, 45, {70, 21, 21}, true, "", 15};
    const auto battery = BatteryFrom(cell, 6);
    EXPECT_EQ(battery.cells, 6);
    EXPECT_EQ(battery.type, BatteryType::LiIon);
    EXPECT_NEAR(battery.resistanceOhm, 0.09, 1.0e-12);
    EXPECT_NEAR(WeightFrom(cell, 6), 0.42, 1.0e-12);
    hobby::Motor bought;
    bought.turnsPerVolt = 1855.0;
    bought.resistanceOhm = 0.05;
    const auto motor = MotorFrom(bought, {900.0, 0.1, 0.7, 33.0});
    EXPECT_EQ(motor.turnsPerVolt, 1855.0);
    EXPECT_EQ(motor.resistanceOhm, 0.05);
    EXPECT_EQ(motor.noLoadCurrentA, 0.7);
    EXPECT_EQ(motor.maxCurrentA, 33.0);
}

} // namespace spark3d::aircraft
