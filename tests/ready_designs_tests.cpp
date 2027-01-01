#include "spark3d/aircraft/flight_plan.hpp"
#include "spark3d/aircraft/own_design.hpp"
#include "spark3d/aircraft/performance.hpp"
#include "spark3d/aircraft/ready_designs.hpp"

#ifdef SPARK3D_READS_STEP
#include "spark3d/io/io_pipeline.hpp"
#endif
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

namespace spark3d::aircraft {
namespace {

const std::filesystem::path kDesigns = SPARK3D_DESIGNS_FOLDER;

TEST(ReadyDesignsTest, AddsMassesUp) {
    const auto sum = AddMasses({{"left", 1.0, {0, 100, 0}, {}}, {"right", 3.0, {0, -100, 0}, {60, 0, 120}}});
    ASSERT_TRUE(sum) << sum.error;
    EXPECT_DOUBLE_EQ(sum.value.massKg, 4.0);
    EXPECT_DOUBLE_EQ(sum.value.centerOfGravity.y, -50.0);
    EXPECT_NEAR(sum.value.inertia.xx, 1.0 * 0.0225 + 3.0 * (0.0025 + 0.0144 / 12), 1e-12);
    EXPECT_NEAR(sum.value.inertia.yy, 3.0 * (0.0036 + 0.0144) / 12, 1e-12);
    EXPECT_NEAR(sum.value.inertia.zz, 1.0 * 0.0225 + 3.0 * (0.0025 + 0.0036 / 12), 1e-12);
    const auto slanted = AddMasses({{"front", 1.0, {100, 0, 50}, {}}, {"rear", 1.0, {-100, 0, -50}, {}}});
    ASSERT_TRUE(slanted) << slanted.error;
    EXPECT_NEAR(slanted.value.inertia.xz, 0.01, 1e-12);
    EXPECT_FALSE(AddMasses({}));
    EXPECT_FALSE(AddMasses({{"balloon", -1.0, {}, {}}}));
}

TEST(ReadyDesignsTest, NamesAuthorsAndLicenses) {
    const auto designs = ReadDesigns(kDesigns);
    ASSERT_TRUE(designs) << designs.error;
    EXPECT_EQ(designs.value.size(), 5U);
    for (const auto& design : designs.value) {
        EXPECT_FALSE(design.author.empty()) << design.id;
        EXPECT_FALSE(design.license.empty()) << design.id;
        EXPECT_NE(design.multirotor.has_value(), design.airplane.has_value()) << design.id;
        if (!design.parts.empty()) {
            EXPECT_TRUE(design.source.starts_with("https://")) << design.id;
            EXPECT_FALSE(design.changes.empty()) << design.id;
            EXPECT_TRUE(!design.licenseFile.empty() || design.licenseLink.starts_with("https://")) << design.id;
        }
    }
}

TEST(ReadyDesignsTest, DronesFlyAndTurn) {
    const auto designs = ReadDesigns(kDesigns);
    ASSERT_TRUE(designs) << designs.error;
    int flown = 0;
    for (const auto& design : designs.value) {
        if (!design.multirotor) {
            continue;
        }
        ++flown;
        const Multirotor& drone = *design.multirotor;
        const auto hover = EstimateHover(drone.drive, drone.massKg, drone.otherPowerW);
        ASSERT_TRUE(hover) << design.id << ": " << hover.error;
        EXPECT_GT(hover.value.thrustToWeight, 2.0) << design.id;
        EXPECT_LT(hover.value.thrustToWeight, 12.0) << design.id;
        EXPECT_GT(hover.value.minutes, 2.0) << design.id;
        EXPECT_LT(hover.value.minutes, 20.0) << design.id;
        // The motor in front on the right turns to the left, seen from above
        for (const auto& motor : drone.motors) {
            EXPECT_EQ(motor.clockwise, motor.at.x * motor.at.y > 0.0) << design.id;
            EXPECT_GT(motor.at.z, 0.0) << design.id;
        }
        const auto pilot = MakeAutopilot(
            drone, [](const flight::FlightSample&) { return MultirotorTarget{{12.0, -6.0, 15.0}, 90.0}; });
        ASSERT_TRUE(pilot) << design.id << ": " << pilot.error;
        const auto flight = FlyMultirotor(drone, {.heightM = 10.0}, 20.0, pilot.value);
        ASSERT_TRUE(flight) << design.id << ": " << flight.error;
        EXPECT_EQ(flight.value.problem, "") << design.id;
        const auto& end = flight.value.record.back();
        EXPECT_NEAR(end.position.x, 12.0, 0.3) << design.id;
        EXPECT_NEAR(end.position.y, -6.0, 0.3) << design.id;
        EXPECT_NEAR(end.position.z, 15.0, 0.3) << design.id;
    }
    EXPECT_EQ(flown, 3);
}

TEST(OwnDesignTest, DronesOfEverySizeFly) {
    const std::vector<DroneSize> sizes = {{},
                                          {"Tiny", 4, 80, false, 40, 1, 300, 0, 3},
                                          {"Racer", 4, 220, false, 127, 6, 1300, 0.05, 6},
                                          {"Six", 6, 700, true, 330, 6, 10000, 1.5, 2.5},
                                          {"Twelve", 12, 1600, false, 380, 12, 20000, 5, 2}};
    for (const auto& size : sizes) {
        const auto data = NewDrone(size);
        ASSERT_TRUE(data) << size.name << ": " << data.error;
        const auto design = ParseDesign(data.value);
        ASSERT_TRUE(design) << size.name << ": " << design.error;
        const Multirotor& drone = *design.value.multirotor;
        const auto hover = EstimateHover(drone.drive, drone.massKg, drone.otherPowerW);
        ASSERT_TRUE(hover) << size.name << ": " << hover.error;
        EXPECT_NEAR(hover.value.thrustToWeight, size.thrustToWeight, 0.05 * size.thrustToWeight) << size.name;
        EXPECT_FALSE(hover.value.fullThrottle.motorOverloaded) << size.name;
        const auto flight = FlyPlan(design.value, {Maneuver::Square, 8.0, 12.0, 5.0, 3.0, 45.0});
        ASSERT_TRUE(flight) << size.name << ": " << flight.error;
        EXPECT_EQ(flight.value.problem, "") << size.name;
        const auto& end = flight.value.record.back().position;
        EXPECT_NEAR(std::hypot(end.x, end.y), 0.0, 0.3) << size.name;
        EXPECT_NEAR(end.z, 8.0, 0.3) << size.name;

        const auto bodies = MakeDroneBodies(size);
        ASSERT_TRUE(bodies) << size.name << ": " << bodies.error;
        EXPECT_EQ(bodies.value.size(), 2U + 2U * static_cast<std::size_t>(size.motorCount)) << size.name;
        const auto again = DroneSizeOf(data.value);
        ASSERT_TRUE(again) << size.name;
        EXPECT_EQ(NewDrone(*again).value, data.value) << size.name;
        EXPECT_FALSE(AirplaneSizeOf(data.value)) << size.name;
    }
}

TEST(OwnDesignTest, AirplanesAreInBalance) {
    const std::vector<AirplaneSize> sizes = {
        {},
        {"Small", 800, 140, 110, 3, 5, "2412", false, 650, 50, 152, 2, 850, 0},
        {"Big", 3000, 320, 220, 3, 3, "4412", false, 2000, 150, 406, 6, 10000, 1.5},
        {"Swept", 1200, 260, 150, 30, 2, "0012", true, 1100, 80, 254, 4, 3000, 0.1}};
    for (const auto& size : sizes) {
        const auto data = NewAirplane(size);
        ASSERT_TRUE(data) << size.name << ": " << data.error;
        const auto design = ParseDesign(data.value);
        ASSERT_TRUE(design) << size.name << ": " << design.error;
        const AirplaneDesign& airplane = *design.value.airplane;
        const auto& wings = airplane.shape.wings;
        const auto balance = EstimateBalance(wings[0], wings[1], airplane.airplane.centerOfGravity.x);
        ASSERT_TRUE(balance) << size.name << ": " << balance.error;
        EXPECT_NEAR(balance.value.staticMargin, 0.15, 0.01) << size.name;
        const auto wing = MeasureWing(wings[0]);
        ASSERT_TRUE(wing) << size.name << ": " << wing.error;
        const auto full = RunDrive(airplane.airplane.drive, 1.0);
        ASSERT_TRUE(full) << size.name << ": " << full.error;
        EXPECT_GT(full.value.thrustN, 0.65 * 9.81 * airplane.airplane.massKg) << size.name;
        EXPECT_FALSE(full.value.motorOverloaded) << size.name;
        const auto bodies = MakeAirplaneBodies(design.value);
        ASSERT_TRUE(bodies) << size.name << ": " << bodies.error;
        EXPECT_EQ(bodies.value.size(), 4U) << size.name;
        const auto again = AirplaneSizeOf(data.value);
        ASSERT_TRUE(again) << size.name;
        EXPECT_EQ(NewAirplane(*again).value, data.value) << size.name;
        EXPECT_FALSE(DroneSizeOf(data.value)) << size.name;
    }
}

TEST(OwnDesignTest, RefusesWhatCantFly) {
    DroneSize drone;
    drone.propellerMm = 400.0;
    EXPECT_NE(NewDrone(drone).error.find("touch each other"), std::string::npos);
    EXPECT_FALSE(MakeDroneBodies(drone));
    drone = {};
    drone.motorCount = 5;
    EXPECT_FALSE(NewDrone(drone));
    drone = {};
    drone.payloadKg = 40.0;
    EXPECT_NE(NewDrone(drone).error.find("battery is too weak"), std::string::npos) << NewDrone(drone).error;
    AirplaneSize airplane;
    airplane.lengthMm = 450.0;
    EXPECT_NE(NewAirplane(airplane).error.find("too short"), std::string::npos) << NewAirplane(airplane).error;
    airplane = {};
    airplane.airfoil = "wing";
    EXPECT_FALSE(NewAirplane(airplane));
    EXPECT_FALSE(DroneSizeOf(""));
    EXPECT_FALSE(AirplaneSizeOf("{}"));
    EXPECT_FALSE(DroneSizeOf("not json"));
}

ReadyDesign Design(const std::string& id) {
    const auto designs = ReadDesigns(kDesigns);
    EXPECT_TRUE(designs) << designs.error;
    for (const auto& design : designs.value) {
        if (design.id == id) {
            return design;
        }
    }
    ADD_FAILURE() << "There is no " << id;
    return {};
}

TEST(ReadyDesignsTest, DronesFlyEveryManeuver) {
    const ReadyDesign apex = Design("apex");
    for (const Maneuver maneuver : ManeuversFor(apex)) {
        const FlightPlan plan{maneuver, 8.0, 12.0, 5.0, 3.0, 45.0};
        const auto flight = FlyPlan(apex, plan);
        ASSERT_TRUE(flight) << flight.error;
        EXPECT_EQ(flight.value.problem, "");
        ASSERT_EQ(flight.value.drive.size() + 1, flight.value.record.size());
        double highest = 0.0;
        double north = 0.0;
        double east = 0.0;
        for (const auto& at : flight.value.record) {
            highest = std::max(highest, at.position.z);
            north = std::max(north, at.position.x);
            east = std::max(east, -at.position.y);
        }
        EXPECT_NEAR(highest, 8.0, 0.5);
        const auto& end = flight.value.record.back().position;
        EXPECT_NEAR(end.x, 0.0, 0.5);
        EXPECT_NEAR(end.y, 0.0, 0.5);
        EXPECT_NEAR(end.z, maneuver == Maneuver::UpAndDown ? 1.0 : 8.0, 0.3);
        if (maneuver == Maneuver::Square) {
            EXPECT_NEAR(north, 12.0, 0.8);
            EXPECT_NEAR(east, 12.0, 0.8);
        } else if (maneuver == Maneuver::Circle) {
            EXPECT_NEAR(north, 6.0, 1.5);
            EXPECT_NEAR(east, 12.0, 1.5);
        }
    }
    EXPECT_FALSE(FlyPlan(apex, {Maneuver::Glide}));
    EXPECT_FALSE(FlyPlan(apex, {Maneuver::Square, 8.0, -1.0}));
}

TEST(ReadyDesignsTest, DronesCarryLessTheLongerTheyFly) {
    const auto loads = MeasureLoads(*Design("openframe-5f").multirotor);
    ASSERT_GT(loads.size(), 5U);
    EXPECT_EQ(loads.front().extraKg, 0.0);
    for (std::size_t i = 1; i < loads.size(); ++i) {
        EXPECT_LT(loads[i].hover.minutes, loads[i - 1].hover.minutes);
        EXPECT_GT(loads[i].hover.hover.throttle, loads[i - 1].hover.hover.throttle);
    }
}

TEST(ReadyDesignsTest, ChangesStayInTheText) {
    const ReadyDesign apex = Design("apex");
    auto change = ValuesOf(apex);
    change.masses.push_back({"Action camera", 0.150, {40.0, 0.0, 80.0}, {}});
    change.drive.battery.capacityMah = 1800.0;
    const auto text = ChangeDesign(apex.data, change);
    ASSERT_TRUE(text) << text.error;
    const auto changed = ParseDesign(text.value);
    ASSERT_TRUE(changed) << changed.error;
    EXPECT_NEAR(changed.value.multirotor->massKg, apex.multirotor->massKg + 0.150, 1e-9);
    EXPECT_GT(changed.value.multirotor->centerOfGravity.x, apex.multirotor->centerOfGravity.x);
    EXPECT_EQ(changed.value.multirotor->drive.battery.capacityMah, 1800.0);
    const auto& before = apex.masses.front();
    EXPECT_NEAR(changed.value.masses.front().at.y, before.at.y, 1e-9);
    EXPECT_NEAR(changed.value.masses.front().size.y, before.size.y, 1e-9);
    EXPECT_EQ(changed.value.author, apex.author);
    EXPECT_EQ(changed.value.multirotor->motors.size(), 4U);
    change.masses.clear();
    EXPECT_FALSE(ChangeDesign(apex.data, change));
    change = ValuesOf(apex);
    change.drive.battery.cells = 0;
    EXPECT_FALSE(ChangeDesign(apex.data, change));
    EXPECT_FALSE(ParseDesign("{}"));
}

TEST(ReadyDesignsTest, PitchBladesAndBatteryTypeStayInTheText) {
    const ReadyDesign trainer = Design("trainer");
    auto change = ValuesOf(trainer);
    EXPECT_EQ(change.drive.propeller.blades, 2);
    EXPECT_GT(change.otherPowerW, 0.0);
    const auto points = change.drive.propeller.points;
    change.otherPowerW = 6.0;
    change.drive.battery.type = BatteryType::LiIon;
    const auto same = ChangeDesign(trainer.data, change);
    ASSERT_TRUE(same) << same.error;
    auto after = ValuesOf(ParseDesign(same.value).value);
    EXPECT_EQ(after.otherPowerW, 6.0);
    EXPECT_EQ(after.drive.battery.type, BatteryType::LiIon);
    EXPECT_EQ(after.drive.propeller.points.size(), points.size()) << "the same propeller keeps its values";

    change.drive.propeller.pitchMm = 7.0 * 25.4;
    change.drive.propeller.blades = 3;
    const auto other = ChangeDesign(trainer.data, change);
    ASSERT_TRUE(other) << other.error;
    after = ValuesOf(ParseDesign(other.value).value);
    EXPECT_EQ(after.drive.propeller.pitchMm, 7.0 * 25.4);
    EXPECT_EQ(after.drive.propeller.blades, 3);
    EXPECT_GT(after.drive.propeller.points.front().thrustCoefficient, 1.3 * points.front().thrustCoefficient);
    change.drive.propeller.pitchMm = 5.0 * 254.0;
    EXPECT_FALSE(ChangeDesign(trainer.data, change));

    // Without a pitch, a new diameter keeps the values.
    change = ValuesOf(trainer);
    change.drive.propeller = {230.0, points};
    const auto unknown = ChangeDesign(trainer.data, change);
    ASSERT_TRUE(unknown) << unknown.error;
    after = ValuesOf(ParseDesign(unknown.value).value);
    EXPECT_EQ(after.drive.propeller.pitchMm, 0.0);
    EXPECT_EQ(after.drive.propeller.points.front().thrustCoefficient, points.front().thrustCoefficient);

    change = ValuesOf(trainer);
    change.otherPowerW = -1.0;
    EXPECT_FALSE(ChangeDesign(trainer.data, change));
    change = ValuesOf(trainer);
    change.drive.battery.usablePart = 1.5;
    EXPECT_FALSE(ChangeDesign(trainer.data, change));
}

TEST(OwnDesignTest, PitchBladesAndBatteryTypeMakeAnotherDrone) {
    DroneSize size;
    size.propellerMm = 7.0 * 25.4;
    size.pitchMm = 3.5 * 25.4;
    size.blades = 3;
    const auto make = [](const DroneSize& wanted) {
        const auto data = NewDrone(wanted);
        EXPECT_TRUE(data) << data.error;
        return ParseDesign(data.value).value;
    };
    const auto lipo = make(size);
    const auto again = DroneSizeOf(lipo.data);
    ASSERT_TRUE(again);
    EXPECT_EQ(again->pitchMm, size.pitchMm);
    EXPECT_EQ(again->blades, 3);
    size.battery = BatteryType::LiIon;
    const auto liIon = make(size);
    EXPECT_EQ(DroneSizeOf(liIon.data)->battery, BatteryType::LiIon);
    EXPECT_LT(liIon.multirotor->massKg, lipo.multirotor->massKg - 0.1);
    size.pitchMm = 4.0 * 25.4;
    EXPECT_GT(make(size).multirotor->drive.propeller.points.front().thrustCoefficient, liIon.multirotor->drive.propeller.points.front().thrustCoefficient);
}

TEST(ReadyDesignsTest, AirplanesHaveBodiesThatPointForward) {
    for (const std::string id : {"trainer", "glider"}) {
        const ReadyDesign design = Design(id);
        const auto bodies = MakeAirplaneBodies(design);
        ASSERT_TRUE(bodies) << bodies.error;
        ASSERT_EQ(bodies.value.size(), 4U);
        std::vector<kernel::BoundingBox> boxes;
        for (const auto& body : bodies.value) {
            EXPECT_GT(kernel::KernelAdapter::ComputeVolume(body.shape).value, 1000.0) << body.name;
            boxes.push_back(kernel::KernelAdapter::ComputeBoundingBox(body.shape).value);
        }
        EXPECT_EQ(bodies.value[0].name, "Fuselage");
        EXPECT_GT(boxes[0].max.x, 200.0); // The nose
        EXPECT_NEAR(boxes[1].min.y, -boxes[1].max.y, 1.0);
        EXPECT_LT(boxes[2].max.x, boxes[1].min.x); // The tail lies behind the wing
        EXPECT_GT(boxes[3].max.z, boxes[2].max.z); // The fin points up
        const kernel::Vec3 center = CenterInFlight(design);
        EXPECT_GT(center.x, boxes[1].min.x);
        EXPECT_LT(center.x, boxes[1].max.x);
    }
    EXPECT_FALSE(MakeAirplaneBodies(Design("apex")));
    EXPECT_FALSE(MakeFuselage({{0.0, 10.0, 10.0, 0.0}}));
    EXPECT_FALSE(MakeFuselage({{0.0, 10.0, 10.0, 0.0}, {-5.0, 10.0, 10.0, 0.0}}));
}

#ifdef SPARK3D_READS_STEP
void Collect(const std::vector<io::AssemblyNode>& nodes, std::vector<kernel::Shape>& into) {
    for (const auto& node : nodes) {
        if (node.children.empty()) {
            into.push_back(node.shape);
        }
        Collect(node.children, into);
    }
}

TEST(ReadyDesignsTest, MotorsSitOnTheParts) {
    const auto designs = ReadDesigns(kDesigns);
    ASSERT_TRUE(designs) << designs.error;
    for (const auto& design : designs.value) {
        std::vector<kernel::BoundingBox> boxes;
        for (const auto& part : design.parts) {
            const auto file = io::IoPipeline::ImportStep(part.file);
            ASSERT_TRUE(file) << design.id << ", " << part.name << ": " << file.error;
            std::vector<kernel::Shape> shapes;
            Collect(file.value.roots, shapes);
            EXPECT_FALSE(shapes.empty()) << design.id << ", " << part.name;
            for (const auto& place : part.places) {
                for (const auto& shape : shapes) {
                    const auto placed = PlacePart(shape, place);
                    ASSERT_TRUE(placed) << design.id << ", " << part.name << ": " << placed.error;
                    boxes.push_back(kernel::KernelAdapter::ComputeBoundingBox(placed.value).value);
                }
            }
        }
        if (!design.multirotor || design.parts.empty()) {
            continue;
        }
        const kernel::Vec3 f = design.forward;
        const kernel::Vec3 u = design.up;
        const kernel::Vec3 left{u.y * f.z - u.z * f.y, u.z * f.x - u.x * f.z, u.x * f.y - u.y * f.x};
        for (const auto& motor : design.multirotor->motors) {
            const auto along = [&](double fx, double lx, double ux) {
                return fx * motor.at.x + lx * motor.at.y + ux * motor.at.z;
            };
            const kernel::Vec3 at{along(f.x, left.x, u.x), along(f.y, left.y, u.y), along(f.z, left.z, u.z)};
            const auto holds = [&](const kernel::BoundingBox& b) {
                return b.min.x < at.x && at.x < b.max.x && b.min.y - 0.1 < at.y && at.y < b.max.y + 0.1 &&
                       b.min.z - 0.1 < at.z && at.z < b.max.z + 0.1 && b.SizeX() < 150.0 && b.SizeZ() < 160.0;
            };
            EXPECT_TRUE(std::any_of(boxes.begin(), boxes.end(), holds)) << design.id << " at " << at.x << ", " << at.y;
        }
    }
}
#endif

#ifdef SPARK3D_AERODYNAMICS_PROGRAM
void FliesLevel(const std::string& id) {
    ReadyDesign read = Design(id);
    ReadyDesign* const design = &read;
    ASSERT_TRUE(design->airplane.has_value());
    Airplane airplane = design->airplane->airplane;
    const double speed = design->airplane->cruiseMs;
    Airflow airflow;
    airflow.speedMs = speed;
    airflow.anglesDeg = {-2.0, 1.0, 4.0, 7.0};
    const auto air =
        AnalyzeAirplane(SPARK3D_AERODYNAMICS_PROGRAM, design->airplane->shape, airplane.centerOfGravity, airflow);
    ASSERT_TRUE(air) << air.error;
    airplane.air = air.value;
    ASSERT_GE(airplane.air.points.size(), 2U);
    const double margin = (airplane.air.points[1].neutralPointMm - airplane.centerOfGravity.x) / airplane.air.chordMm;
    EXPECT_GT(margin, 0.05);
    EXPECT_LT(margin, 0.3);

    const auto trim = FindTrim(airplane, speed);
    ASSERT_TRUE(trim) << trim.error;
    EXPECT_LT(std::abs(trim.value.elevatorDeg), 8.0);
    EXPECT_LT(trim.value.throttle, 0.7);
    flight::FlightStart start;
    start.heightM = 50.0;
    start.velocity = {speed, 0.0, 0.0};
    start.pitchDeg = trim.value.angleOfAttackDeg;
    const auto flight = FlyAirplane(airplane, start, 20.0, trim.value);
    ASSERT_TRUE(flight) << flight.error;
    EXPECT_EQ(flight.value.problem, "");
    for (const auto& at : flight.value.record) {
        ASSERT_NEAR(at.heightAboveGround, 50.0, 3.0) << at.time;
    }

    const auto performance = MeasurePerformance(airplane);
    ASSERT_TRUE(performance) << performance.error;
    EXPECT_NEAR(performance.value.staticMargin, margin, 0.03);
    const auto& speeds = performance.value.speeds;
    EXPECT_LT(speeds.front().speedMs, 0.9 * speed);
    EXPECT_GT(speeds.back().speedMs, 1.4 * speed);
    for (const auto& point : speeds) {
        EXPECT_GT(point.minutes, 2.0);
        EXPECT_GT(point.liftToDrag, 3.0);
        EXPECT_LT(point.liftToDrag, 25.0);
    }

    design->airplane->airplane = airplane;
    const double across = 1.2 * SmallestCircleM(speed);
    const auto circle = FlyPlan(*design, {Maneuver::Circle, 40.0, across, speed, 2.0, 60.0});
    ASSERT_TRUE(circle) << circle.error;
    EXPECT_EQ(circle.value.problem, "");
    double east = 0.0;
    double back = 1.0e9; // How close it comes to the start again
    for (const auto& at : circle.value.record) {
        ASSERT_NEAR(at.heightAboveGround, 40.0, 4.0) << at.time;
        ASSERT_NEAR(at.airspeed, speed, 0.2 * speed) << at.time;
        ASSERT_NEAR(std::hypot(at.position.x, at.position.y + 0.5 * across), 0.5 * across, 0.12 * across) << at.time;
        east = std::max(east, -at.position.y);
        if (at.time > 10.0) {
            back = std::min(back, std::hypot(at.position.x, at.position.y));
        }
    }
    EXPECT_NEAR(east, across, 0.12 * across);
    EXPECT_LT(back, 0.12 * across);
    EXPECT_FALSE(FlyPlan(*design, {Maneuver::Circle, 40.0, 0.5 * across, speed}));

    const auto climb = FlyPlan(*design, {Maneuver::Climb, 40.0, 20.0, speed});
    ASSERT_TRUE(climb) << climb.error;
    EXPECT_NEAR(climb.value.record.back().heightAboveGround, 60.0, 1.5);
    EXPECT_NEAR(climb.value.record.back().airspeed, speed, 1.0);

    const auto glide = FlyPlan(*design, {Maneuver::Glide, 30.0, 1.0, speed});
    ASSERT_TRUE(glide) << glide.error;
    EXPECT_EQ(glide.value.problem, "");
    EXPECT_NEAR(glide.value.record.back().heightAboveGround, 0.0, 0.2);
    EXPECT_GT(glide.value.record.back().position.x, 6.0 * 30.0);
}

TEST(ReadyDesignsTest, TrainerFliesLevel) { FliesLevel("trainer"); }
TEST(ReadyDesignsTest, GliderFliesLevel) { FliesLevel("glider"); }
#endif

TEST(ReadyDesignsTest, SaysWhichDesignIsBroken) {
    const auto folder = std::filesystem::temp_directory_path() / "spark3d-ready-designs-test";
    std::filesystem::remove_all(folder);
    EXPECT_FALSE(ReadDesigns(folder));
    std::filesystem::create_directories(folder / "odd");
    const auto none = ReadDesigns(folder);
    ASSERT_TRUE(none) << none.error;
    EXPECT_TRUE(none.value.empty());
    std::ofstream(folder / "odd" / "design.json") << R"({"name": "Odd"})";
    const auto broken = ReadDesigns(folder);
    EXPECT_FALSE(broken);
    EXPECT_NE(broken.error.find("odd"), std::string::npos);
    std::filesystem::remove_all(folder);
}

} // namespace
} // namespace spark3d::aircraft
