#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <TopLoc_Location.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gtest/gtest.h>

#include <cmath>
#include <vector>

// Shells of bodies with many teeth and of round bodies with grooves.
namespace {

using namespace spark3d::kernel;

constexpr double kWall = 1.5;

double Volume(const Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}

Shape Joined(const Shape& a, const Shape& b, BooleanOp how) {
    const auto made = KernelAdapter::Boolean(a, b, how);
    EXPECT_TRUE(made) << made.error;
    return made.value;
}

Shape Rod(double radius, double length, const Vec3& from) {
    const auto rod = KernelAdapter::MakeCylinder(radius, length, Axis3{from, {0.0, 0.0, 1.0}});
    EXPECT_TRUE(rod) << rod.error;
    return rod.value;
}

/// A bar of 164 x 20 x 10 mm with 40 teeth, 2 mm wide and 5 mm high, along one side.
Shape Rack() {
    const auto blank = KernelAdapter::MakeBox(164.0, 25.0, 10.0);
    EXPECT_TRUE(blank) << blank.error;
    Shape rack = blank.value;
    for (int i = 0; i <= 40; ++i) {
        const double from = i == 0 ? 0.0 : 4.0 * i + 1.0;
        const double to = i == 40 ? 164.0 : 4.0 * i + 3.0;
        const auto gap = KernelAdapter::MakeBox(to - from, 5.0, 10.0, {from, 20.0, 0.0});
        rack = Joined(rack, gap.value, BooleanOp::Cut);
    }
    return rack;
}

/// How much area the room inside the walls has. The teeth stay full, and it bulges a little towards each of them.
double RoomInRack(double wallBehind) {
    const double bulge = 2.0 * (kWall - 0.5 * std::sqrt(kWall * kWall - 1.0) - 0.5 * kWall * kWall * std::asin(1.0 / kWall));
    return 161.0 * (20.0 - kWall - wallBehind) + 40.0 * bulge;
}

std::vector<int> FacesLooking(const Shape& body, const Vec3& way, double least) {
    std::vector<int> out;
    for (const FaceInfo& face : KernelAdapter::EnumerateFaces(body)) {
        const double along = face.normal.x * way.x + face.normal.y * way.y + face.normal.z * way.z;
        if (face.surfaceType == FaceSurfaceType::Plane && along > 0.999 && face.area > least) {
            out.push_back(face.index);
        }
    }
    return out;
}

void ExpectShell(const Shape& body, const std::vector<int>& open, double room) {
    TopologyHistory history;
    const auto walls = KernelAdapter::HollowSolid(body, open, -kWall, &history);
    ASSERT_TRUE(walls) << walls.error;
    EXPECT_TRUE(KernelAdapter::Validate(walls.value).isValid);
    EXPECT_NEAR(Volume(body) - Volume(walls.value), room, 1.0e-4 * room);
    EXPECT_EQ(history.faces.size(), KernelAdapter::EnumerateFaces(body).size());
}

TEST(ShellDetailsTest, NarrowTeethStayFull) {
    const Shape rack = Rack();
    ASSERT_GT(KernelAdapter::EnumerateFaces(rack).size(), 150U);
    ExpectShell(rack, {}, RoomInRack(kWall) * (10.0 - 2.0 * kWall));
}

TEST(ShellDetailsTest, OpensTheEndOfABodyWithTeeth) {
    const Shape rack = Rack();
    const auto top = FacesLooking(rack, {0.0, 0.0, 1.0}, 1000.0);
    ASSERT_EQ(top.size(), 1U);
    ExpectShell(rack, top, RoomInRack(kWall) * (10.0 - kWall));
}

TEST(ShellDetailsTest, OpensTheSideOfABodyWithTeeth) {
    const Shape rack = Rack();
    const auto back = FacesLooking(rack, {0.0, -1.0, 0.0}, 1000.0);
    ASSERT_EQ(back.size(), 1U);
    ExpectShell(rack, back, RoomInRack(0.0) * (10.0 - 2.0 * kWall));
}

TEST(ShellDetailsTest, ALeaningBodyWithTeethWorksToo) {
    gp_Trsf turn;
    turn.SetRotation(gp_Ax1(gp_Pnt(3.0, 4.0, 5.0), gp_Dir(1.0, 2.0, 0.5)), 0.7);
    const Shape leaning = FromOcctShape(OcctShape(Rack()).Moved(TopLoc_Location(turn)));
    ExpectShell(leaning, {}, RoomInRack(kWall) * (10.0 - 2.0 * kWall));
}

TEST(ShellDetailsTest, GoesAroundGroovesInADome) {
    const auto ball = [](double radius, double from) {
        const auto whole = KernelAdapter::MakeSphere(radius);
        EXPECT_TRUE(whole) << whole.error;
        return Joined(whole.value, Rod(40.0, 40.0, {0.0, 0.0, from}), BooleanOp::Common);
    };
    Shape dome = ball(20.0, 0.0);
    Shape room = ball(20.0 - kWall, kWall);
    for (const double angle : {0.3, 2.4, 4.5}) {
        const Vec3 at{22.0 * std::cos(angle), 22.0 * std::sin(angle), -5.0};
        dome = Joined(dome, Rod(5.0, 40.0, at), BooleanOp::Cut);
        room = Joined(room, Rod(5.0 + kWall, 40.0, at), BooleanOp::Cut);
    }
    ExpectShell(dome, {}, Volume(room));
}

} // namespace
