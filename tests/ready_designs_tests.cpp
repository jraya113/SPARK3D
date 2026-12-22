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
    const auto designs = ReadDesigns(kDesigns);
    ASSERT_TRUE(designs) << designs.error;
    const auto design =
        std::find_if(designs.value.begin(), designs.value.end(), [&](const auto& d) { return d.id == id; });
    ASSERT_NE(design, designs.value.end());
    ASSERT_TRUE(design->airplane.has_value());
    Airplane airplane = design->airplane->airplane;
    const double speed = design->airplane->cruiseMs;
    Airflow airflow;
    airflow.speedMs = speed;
    airflow.anglesDeg = {-2.0, 1.0, 4.0};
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
