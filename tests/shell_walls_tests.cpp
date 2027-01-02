#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

// Bodies that Open CASCADE hollows out wrongly or not at all, and roundings that are too large for a body.
namespace {

using namespace spark3d::kernel;

constexpr double kPi = std::numbers::pi;

double Volume(const Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}

Shape Joined(const Shape& a, const Shape& b, BooleanOp how) {
    const auto made = KernelAdapter::Boolean(a, b, how);
    EXPECT_TRUE(made) << made.error;
    return made.value;
}

Shape Rod(double radius, double from, double to) {
    const auto rod = KernelAdapter::MakeCylinder(radius, to - from, Axis3{{0.0, 0.0, from}, {0.0, 0.0, 1.0}});
    EXPECT_TRUE(rod) << rod.error;
    return rod.value;
}

/// The flat faces at this height that look up or down. Joining bodies can leave more than one.
std::vector<int> FlatFacesAt(const Shape& body, double z, double direction) {
    std::vector<int> out;
    for (const FaceInfo& face : KernelAdapter::EnumerateFaces(body)) {
        if (face.surfaceType == FaceSurfaceType::Plane && std::abs(face.centroid.z - z) < 1.0e-6 && face.normal.z * direction > 0.9) {
            out.push_back(face.index);
        }
    }
    EXPECT_FALSE(out.empty()) << "No flat face at " << z;
    return out;
}

/// The round edges of this radius at this height.
std::vector<int> CirclesAt(const Shape& body, double z, double radius) {
    std::vector<int> out;
    for (const EdgeInfo& edge : KernelAdapter::EnumerateEdges(body)) {
        const bool isAtHeight = std::abs(edge.start.z - z) < 1.0e-6 && std::abs(edge.end.z - z) < 1.0e-6;
        if (edge.curveType == EdgeCurveType::Circle && isAtHeight && std::abs(std::hypot(edge.start.x, edge.start.y) - radius) < 1.0e-6) {
            out.push_back(edge.index);
        }
    }
    EXPECT_FALSE(out.empty()) << "No round edge at " << z;
    return out;
}

/// Checks that a Shell works and holds this much. Also checks that no face of the body before is lost.
void ExpectWalls(const Shape& body, const std::vector<int>& open, double wall, double volume, double tolerance = 1.0e-3) {
    TopologyHistory history;
    const auto walls = KernelAdapter::HollowSolid(body, open, -wall, &history);
    ASSERT_TRUE(walls) << walls.error;
    EXPECT_NEAR(Volume(walls.value), volume, tolerance * volume);
    EXPECT_TRUE(KernelAdapter::Validate(walls.value).isValid);
    const auto faces = KernelAdapter::EnumerateFaces(body);
    ASSERT_EQ(history.faces.size(), faces.size());
    for (const FaceInfo& face : faces) {
        if (std::find(open.begin(), open.end(), face.index) == open.end()) {
            EXPECT_FALSE(history.faces[static_cast<std::size_t>(face.index)].empty()) << "face " << face.index;
        }
    }
}

TEST(ShellWallsTest, OpensAFaceWithAnInsideCorner) {
    // A step: the lower top is open, and the taller block stands beside it.
    const auto low = KernelAdapter::MakeBox(60.0, 40.0, 10.0);
    const auto tall = KernelAdapter::MakeBox(20.0, 40.0, 30.0);
    const Shape step = Joined(low.value, tall.value, BooleanOp::Fuse);
    // The space below the lower top, the space in the tall block, and the wall between them that ends in the opening
    const double inside = 56.0 * 36.0 * 8.0 + 16.0 * 36.0 * 18.0;
    ExpectWalls(step, FlatFacesAt(step, 10.0, 1.0), 2.0, Volume(step) - inside);
}

TEST(ShellWallsTest, SaysWhenTheWallsWouldFallApart) {
    // The open ring lies all around the post, so nothing holds the walls of the post.
    const Shape body = Joined(Rod(30.0, 0.0, 10.0), Rod(10.0, 0.0, 30.0), BooleanOp::Fuse);
    const auto walls = KernelAdapter::HollowSolid(body, FlatFacesAt(body, 10.0, 1.0), -2.0);
    ASSERT_FALSE(walls);
    EXPECT_NE(walls.error.find("loose pieces"), std::string::npos) << walls.error;
}

TEST(ShellWallsTest, OpensAFaceThatRunsSmoothlyIntoTheNext) {
    // A cup with a rounded bottom and a sharp edge at the top. The flat bottom is open.
    const Shape rod = Rod(20.0, 0.0, 50.0);
    const auto cup = KernelAdapter::FilletEdges(rod, CirclesAt(rod, 0.0, 20.0), 5.0);
    ASSERT_TRUE(cup) << cup.error;
    // The rounding keeps a quarter ring of 5 to 3 mm around a circle of 15 mm. Pappus gives its volume.
    const double ringArea = kPi * (25.0 - 9.0) / 4.0;
    const double ringCenter = 4.0 / (3.0 * kPi) * (125.0 - 27.0) / (25.0 - 9.0);
    const double walls = ringArea * 2.0 * kPi * (15.0 + ringCenter) + kPi * (400.0 - 324.0) * 45.0 + kPi * 324.0 * 2.0;
    ExpectWalls(cup.value, FlatFacesAt(cup.value, 0.0, -1.0), 2.0, walls);
}

TEST(ShellWallsTest, HollowsTheWallsOfATray) {
    // The round edges run smoothly into the flat bottom, which is open, and the rim has sharp edges.
    const auto edgesWhere = [](const Shape& body, const auto& isWanted) {
        std::vector<int> out;
        for (const auto& edge : KernelAdapter::EnumerateEdges(body)) {
            if (isWanted(edge)) {
                out.push_back(edge.index);
            }
        }
        return out;
    };
    const auto block = KernelAdapter::MakeBox(60.0, 40.0, 20.0);
    const auto corners = edgesWhere(block.value, [](const auto& e) { return std::abs(e.start.z - e.end.z) > 1.0; });
    const auto round = KernelAdapter::FilletEdges(block.value, corners, 10.0);
    ASSERT_TRUE(round) << round.error;
    const auto bottom = edgesWhere(round.value, [](const auto& e) { return e.start.z < 1.0e-6 && e.end.z < 1.0e-6; });
    const auto pillow = KernelAdapter::FilletEdges(round.value, bottom, 5.0);
    ASSERT_TRUE(pillow) << pillow.error;
    const auto tray = KernelAdapter::HollowSolid(pillow.value, FlatFacesAt(pillow.value, 20.0, 1.0), -2.0);
    ASSERT_TRUE(tray) << tray.error;

    constexpr double kThin = 0.5;
    const auto closed = KernelAdapter::HollowSolid(tray.value, std::vector<int>{}, -kThin);
    ASSERT_TRUE(closed) << closed.error;
    // The open face is a rectangle of 50 x 30 mm with corners of 5 mm.
    const double area = 50.0 * 30.0 - (4.0 - kPi) * 25.0;
    const double walls = KernelAdapter::ComputeVolume(closed.value).value - area * kThin;
    ExpectWalls(tray.value, FlatFacesAt(tray.value, 0.0, -1.0), kThin, walls, 1.0e-3);
}

TEST(ShellWallsTest, OpensThePointedEndOfAPin) {
    const Shape rod = Rod(2.5, 0.0, 60.0);
    std::vector<int> ends = CirclesAt(rod, 0.0, 2.5);
    const auto other = CirclesAt(rod, 60.0, 2.5);
    ends.insert(ends.end(), other.begin(), other.end());
    const auto pin = KernelAdapter::ChamferEdges(rod, ends, 0.5);
    ASSERT_TRUE(pin) << pin.error;
    ExpectWalls(pin.value, FlatFacesAt(pin.value, 0.0, -1.0), 1.0, 760.5, 2.0e-3);
    ExpectWalls(pin.value, {}, 1.0, 765.0, 2.0e-3);
}

TEST(ShellWallsTest, SaysAtOnceThatAWallLeavesNoRoom) {
    // Open CASCADE itself works for minutes on some walls that are thicker than the body.
    const Shape rod = Rod(2.5, 0.0, 60.0);
    const auto walls = KernelAdapter::HollowSolid(rod, FlatFacesAt(rod, 0.0, -1.0), -3.0);
    EXPECT_FALSE(walls);
    EXPECT_NE(walls.error.find("no room is left inside"), std::string::npos) << walls.error;
}

TEST(ShellWallsTest, WallsOfAShaftGoAroundItsKeyway) {
    Shape shaft = Joined(Rod(12.0, 0.0, 40.0), Rod(16.0, 40.0, 60.0), BooleanOp::Fuse);
    const auto key = KernelAdapter::MakeBox(8.0, 8.0, 25.0, {-4.0, 8.0, 10.0});
    shaft = Joined(shaft, key.value, BooleanOp::Cut);
    const auto walls = KernelAdapter::HollowSolid(shaft, FlatFacesAt(shaft, 0.0, -1.0), -2.0);
    ASSERT_TRUE(walls) << walls.error;
    // No place in the walls beside the key is thinner than it should be, so nothing is left of a rod in the middle.
    const Shape middle = Joined(Rod(5.9, 0.0, 57.9), Rod(9.9, 0.0, 7.9), BooleanOp::Fuse);
    const auto touching = KernelAdapter::Boolean(walls.value, middle, BooleanOp::Common);
    EXPECT_LT(touching ? Volume(touching.value) : 0.0, 1.0e-3);
    const auto around = KernelAdapter::MakeBox(12.0, 2.0, 25.0, {-6.0, 6.01, 10.0});
    EXPECT_NEAR(Volume(Joined(walls.value, around.value, BooleanOp::Common)), 12.0 * 1.99 * 25.0, 1.0);
}

TEST(ShellWallsTest, ThinPartsAreNotTurnedInsideOut) {
    // A tube with a wall of 5 mm on a thick flange that is open below. Walls of 3 mm fill the tube, but not the flange.
    Shape body = Joined(Rod(55.0, 0.0, 12.0), Rod(25.0, 0.0, 60.0), BooleanOp::Fuse);
    body = Joined(body, Rod(20.0, -1.0, 61.0), BooleanOp::Cut);
    const auto walls = KernelAdapter::HollowSolid(body, FlatFacesAt(body, 0.0, -1.0), -3.0);
    ASSERT_TRUE(walls) << walls.error;
    const Shape tube = Joined(Rod(25.0, 15.0, 60.0), Rod(20.0, 14.0, 61.0), BooleanOp::Cut);
    EXPECT_NEAR(Volume(Joined(walls.value, tube, BooleanOp::Common)), Volume(tube), 1.0e-3);
    EXPECT_NEAR(Volume(body) - Volume(walls.value), kPi * (52.0 * 52.0 - 23.0 * 23.0) * 9.0, 100.0);
}

TEST(ShellWallsTest, OpensADomeFromBelow) {
    const auto ball = KernelAdapter::MakeSphere(30.0);
    const Shape dome = Joined(ball.value, Rod(40.0, 0.0, 40.0), BooleanOp::Common);
    ExpectWalls(dome, FlatFacesAt(dome, 0.0, -1.0), 2.0, 2.0 / 3.0 * kPi * (27000.0 - 21952.0));
}

TEST(ShellWallsTest, TooThickWallsNameTheThickness) {
    const auto plate = KernelAdapter::MakeBox(60.0, 40.0, 10.0);
    const auto walls = KernelAdapter::HollowSolid(plate.value, FlatFacesAt(plate.value, 10.0, 1.0), -11.0);
    ASSERT_FALSE(walls);
    EXPECT_NE(walls.error.find("too thick"), std::string::npos) << walls.error;
}

TEST(EdgeChecksTest, RoundsAnEdgeOfADividedFace) {
    // Two pieces of a rod joined to one, with its faces and edges in pieces
    const auto front = KernelAdapter::MakeBox(35.0, 60.0, 60.0, {-30.0, -30.0, -10.0});
    const auto back = KernelAdapter::MakeBox(35.0, 60.0, 60.0, {5.0, -30.0, -10.0});
    const Shape rod = Rod(20.0, 0.0, 40.0);
    const Shape both =
        Joined(Joined(rod, front.value, BooleanOp::Common), Joined(rod, back.value, BooleanOp::Common), BooleanOp::Fuse);
    const auto edges = CirclesAt(both, 40.0, 20.0);
    TopologyHistory history;
    const auto rounded = KernelAdapter::FilletEdges(both, {edges.front()}, 2.0, &history);
    ASSERT_TRUE(rounded) << rounded.error;
    EXPECT_LT(Volume(rounded.value), Volume(both));
    EXPECT_EQ(history.edges.size(), KernelAdapter::EnumerateEdges(both).size());
}

TEST(EdgeChecksTest, RefusesARoundingThatFillsAHole) {
    // The ring below is 5 mm wide, so a radius of 5 mm reaches the blind hole.
    const Shape post = Joined(Rod(9.0, 0.0, 30.0), Rod(4.0, -1.0, 10.0), BooleanOp::Cut);
    const auto edge = CirclesAt(post, 0.0, 9.0);
    for (const double size : {1.0, 3.0, 5.0}) {
        const auto rounded = KernelAdapter::FilletEdges(post, edge, size);
        const double area = size * size * (1.0 - kPi / 4.0);
        if (rounded) {
            const double taken = Volume(post) - Volume(rounded.value);
            EXPECT_GT(taken, 0.9 * area * 2.0 * kPi * (9.0 - size)) << size;
            EXPECT_LT(taken, area * 2.0 * kPi * 9.0) << size;
        } else {
            EXPECT_GT(size, 4.0) << rounded.error;
            EXPECT_NE(rounded.error.find("smaller"), std::string::npos) << rounded.error;
        }
    }
}

TEST(EdgeChecksTest, RoundsInsideCornersWithMoreMaterial) {
    const Shape body = Joined(Rod(30.0, 0.0, 10.0), Rod(10.0, 0.0, 30.0), BooleanOp::Fuse);
    const auto corner = CirclesAt(body, 10.0, 10.0);
    const auto rounded = KernelAdapter::FilletEdges(body, corner, 3.0);
    ASSERT_TRUE(rounded) << rounded.error;
    EXPECT_GT(Volume(rounded.value), Volume(body));
    const auto slanted = KernelAdapter::ChamferEdges(body, corner, 3.0);
    ASSERT_TRUE(slanted) << slanted.error;
    EXPECT_NEAR(Volume(slanted.value) - Volume(body), 4.5 * 2.0 * kPi * 11.0, 0.1);
}

} // namespace
