#include "spark3d/aircraft/aerodynamics.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <functional>
#include <string>

namespace {

using namespace spark3d::aircraft;
using Sides = ControlSurface::Sides;

WingStation Station(double span, double chord, double leadingEdge, double twist, double dihedral, const char* naca) {
    return {span, chord, leadingEdge, twist, dihedral, NacaAirfoil(naca).value};
}

/// A model airplane of 2.9 m with an elevator, ailerons and a rudder.
AirplaneShape ModelAirplane() {
    WingSpec wing;
    wing.stations = {Station(0, 250, 0, 0, 3.5, "2413"), Station(750, 200, 30, -2.5, 7.5, "2413"),
                     Station(1470, 130, 65, -3.5, 0, "2413")};
    WingSpec tail;
    tail.stations = {Station(0, 130, 0, 0, 0, "0009"), Station(247, 110, 10, 0, 0, "0009")};
    tail.rootLeadingEdge = {870, 0, 210};
    tail.incidenceDeg = -2.5;
    WingSpec fin;
    fin.stations = {Station(0, 190, 0, 0, 0, "0009"), Station(170, 90, 60, 0, 0, "0009")};
    fin.rootLeadingEdge = {830, 0, 10};
    fin.fin = true;
    return {{wing, tail, fin},
            {{"elevator", 1, 0, 247, 0.7, Sides::Together},
             {"aileron", 0, 900, 1400, 0.75, Sides::Opposite},
             {"rudder", 2, 0, 170, 0.7, Sides::Together}}};
}

const spark3d::kernel::Vec3 kCenter{85.572, 0, 19.146};

/// The program itself is not needed for what is refused before it starts.
std::string Refusal(const std::function<void(AirplaneShape&, Airflow&)>& change) {
    AirplaneShape airplane = ModelAirplane();
    Airflow airflow;
    change(airplane, airflow);
    return AnalyzeAirplane("no-such-program", airplane, kCenter, airflow).error;
}

TEST(AerodynamicsTest, RefusesWhatCannotBeAnalyzed) {
    const auto contains = [](const std::string& text, const char* part) {
        return text.find(part) != std::string::npos;
    };
    EXPECT_TRUE(contains(Refusal([](auto&, auto&) {}), "is missing"));
    EXPECT_TRUE(contains(Refusal([](auto& a, auto&) { a.wings.clear(); }), "main wing"));
    EXPECT_TRUE(contains(Refusal([](auto& a, auto&) { a.wings[1].stations.pop_back(); }), "root and a tip"));
    EXPECT_TRUE(contains(Refusal([](auto& a, auto&) { a.wings[1].mirrored = false; }), "one side only"));
    EXPECT_TRUE(contains(Refusal([](auto& a, auto&) { a.controls[0].wing = 3; }), "does not exist"));
    EXPECT_TRUE(contains(Refusal([](auto& a, auto&) { a.controls[0].toMm = 300; }), "does not fit"));
    EXPECT_TRUE(contains(Refusal([](auto& a, auto&) { a.controls[0].hinge = 1.0; }), "hinge"));
    EXPECT_TRUE(contains(Refusal([](auto& a, auto&) { a.controls[2].sides = Sides::Opposite; }), "two sides"));
    EXPECT_TRUE(contains(Refusal([](auto& a, auto&) { a.controls.push_back({"flap", 0, 300, 900, 0.7}); }), "touches"));
    EXPECT_TRUE(contains(Refusal([](auto&, auto& f) { f.speedMs = 0; }), "speed"));
    EXPECT_TRUE(contains(Refusal([](auto&, auto& f) { f.anglesDeg = {45}; }), "30 degrees"));
}

#ifdef SPARK3D_AERODYNAMICS_PROGRAM
TEST(AerodynamicsTest, AgreesWithAvl) {
    Airflow airflow;
    airflow.anglesDeg = {4, 2};
    const auto result = AnalyzeAirplane(SPARK3D_AERODYNAMICS_PROGRAM, ModelAirplane(), kCenter, airflow);
    ASSERT_TRUE(result) << result.error;
    ASSERT_EQ(result.value.points.size(), 2U);
    EXPECT_NEAR(result.value.areaMm2, 572438, 10);
    const AeroPoint& p = result.value.points[0];
    EXPECT_NEAR(p.angleDeg, 2.0, 1e-6);

    // AVL 3.x gives the second value of each line, for the same airplane.
    EXPECT_NEAR(p.lift, 0.2004, 0.02);
    EXPECT_NEAR(p.inducedDrag, 0.00119, 0.0003);
    EXPECT_NEAR(p.pitch, 0.0028, 0.01);
    EXPECT_NEAR(p.liftByAngle, 5.655, 0.15);
    EXPECT_NEAR(p.pitchByAngle, -0.974, 0.12);
    EXPECT_NEAR(p.sideBySlip, -0.110, 0.015);
    EXPECT_NEAR(p.rollBySlip, -0.112, 0.01);
    EXPECT_NEAR(p.yawBySlip, 0.0168, 0.004);
    EXPECT_NEAR(p.liftByPitchRate, 8.50, 0.4);
    EXPECT_NEAR(p.pitchByPitchRate, -13.93, 0.9);
    EXPECT_NEAR(p.rollByRollRate, -0.629, 0.03);
    EXPECT_NEAR(p.rollByYawRate, 0.0418, 0.01);
    EXPECT_NEAR(p.yawByYawRate, -0.0125, 0.003);
    EXPECT_NEAR(p.neutralPointMm, 120.4, 5.0);
    ASSERT_EQ(p.controls.size(), 3U);
    EXPECT_EQ(p.controls[0].name, "elevator");
    EXPECT_NEAR(p.controls[0].lift, 0.268, 0.03);
    EXPECT_NEAR(p.controls[0].pitch, -1.064, 0.08);
    EXPECT_NEAR(p.controls[0].roll, 0.0, 0.001);
    EXPECT_NEAR(p.controls[1].roll, -0.297, 0.03);
    EXPECT_NEAR(p.controls[1].pitch, 0.0, 0.001);
    EXPECT_NEAR(p.controls[2].side, 0.0544, 0.008);
    EXPECT_NEAR(p.controls[2].yaw, -0.0159, 0.003);

    // AVL has no friction. A wing like this one has a profile drag of about 0.01.
    EXPECT_GT(p.drag - p.inducedDrag, 0.006);
    EXPECT_LT(p.drag - p.inducedDrag, 0.018);
    // The angles come back in order.
    EXPECT_NEAR(result.value.points[1].angleDeg, 4.0, 1e-6);
    EXPECT_NEAR(result.value.points[1].lift - p.lift, 5.655 * 2.0 / 57.2958, 0.01);
}
#endif

} // namespace
