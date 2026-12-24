#include "spark3d/viewport/camera_math.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

using namespace spark3d;
using kernel::Vec3;
using viewport::CameraState;
using viewport::CubeFrame;
using viewport::CubeZone;

namespace {

constexpr double kPi = std::numbers::pi;

Vec3 ToVec(const std::array<double, 3>& a) {
    return {a[0], a[1], a[2]};
}

void ExpectNear(const Vec3& a, const Vec3& b, double tolerance = 1.0e-9) {
    EXPECT_NEAR(a.x, b.x, tolerance);
    EXPECT_NEAR(a.y, b.y, tolerance);
    EXPECT_NEAR(a.z, b.z, tolerance);
}

double Distance(const CameraState& camera) {
    double sum = 0.0;
    for (std::size_t i = 0; i < 3; ++i) {
        sum += std::pow(camera.position[i] - camera.focalPoint[i], 2);
    }
    return std::sqrt(sum);
}

CameraState Looking(const Vec3& direction, const Vec3& up, const Vec3& center = {10, 20, 30}) {
    return viewport::FacingCamera({}, center, direction, up);
}

Vec3 UpOnScreen(const CameraState& camera) {
    return viewport::AxesOf(camera).up;
}

const CubeFrame kFrame{};

} // namespace

TEST(CameraTest, FacingCameraLooksAtTheCenterFromTheGivenSide) {
    const CameraState before;
    const CameraState camera = viewport::FacingCamera(before, {1, 2, 3}, {0, 0, 5}, {0, 1, 0.4});
    ExpectNear(ToVec(camera.focalPoint), {1, 2, 3});
    ExpectNear(viewport::DirectionToCamera(camera), {0, 0, 1});
    ExpectNear(UpOnScreen(camera), {0, 1, 0});
    EXPECT_NEAR(Distance(camera), Distance(before), 1.0e-9);
    // An up along the line of sight says nothing, but the camera must still be a valid one.
    ExpectNear(viewport::DirectionToCamera(viewport::FacingCamera(before, {}, {0, 0, 1}, {0, 0, 1})), {0, 0, 1});
}

TEST(CameraTest, TurnedCameraKeepsThePivotInPlaceOnTheScreen) {
    const CameraState before = Looking({1, -1, 0.8}, {0, 0, 1});
    const Vec3 pivot{25, 5, 40};
    const CameraState after = viewport::TurnedCamera(before, pivot, {0, 0, 1}, {0, 1, 0});
    ExpectNear(viewport::DirectionToCamera(after), {0, 0, 1});
    ExpectNear(UpOnScreen(after), {0, 1, 0});
    const auto a = viewport::ProjectToScreen(before, 800, 600, pivot);
    const auto b = viewport::ProjectToScreen(after, 800, 600, pivot);
    ASSERT_TRUE(a && b);
    EXPECT_NEAR(a->x, b->x, 1.0e-6);
    EXPECT_NEAR(a->y, b->y, 1.0e-6);
}

TEST(CameraTest, UprightCameraNeverTiltsTheModel) {
    CameraState camera = Looking({1, -1, 0.8}, {0, 0, 1});
    const double high = viewport::DirectionToCamera(camera).z;
    for (int i = 0; i < 7; ++i) {
        camera = viewport::UprightCamera(camera, 40.0, 0.0);
        EXPECT_NEAR(viewport::DirectionToCamera(camera).z, high, 1.0e-9) << "a level drag looks from the same height";
        EXPECT_NEAR(viewport::AxesOf(camera).right.z, 0.0, 1.0e-9);
    }
    camera = viewport::UprightCamera(camera, 0.0, 300.0); // Stops right above
    ExpectNear(viewport::DirectionToCamera(camera), {0, 0, 1}, 1.0e-6);
    camera = viewport::UprightCamera(camera, 0.0, -30.0);
    EXPECT_NEAR(viewport::DirectionToCamera(camera).z, std::sin(kPi / 3), 1.0e-6);
    EXPECT_GT(UpOnScreen(camera).z, 0.0);

    // From above, a level drag turns the model on the screen.
    const CameraState above = viewport::UprightCamera(Looking({0, 0, 1}, {0, 1, 0}), 90.0, 0.0);
    ExpectNear(viewport::DirectionToCamera(above), {0, 0, 1}, 1.0e-6);
    ExpectNear(UpOnScreen(above), {-1, 0, 0}, 1.0e-6);
    ExpectNear(ToVec(above.focalPoint), {10, 20, 30});
    EXPECT_NEAR(Distance(above), Distance(camera), 1.0e-9);
}

TEST(CameraTest, OrbitedCameraGoesAroundThePivot) {
    const CameraState after = viewport::OrbitedCamera(Looking({0, -1, 0}, {0, 0, 1}, {}), {}, {0, 0, 2}, kPi / 2);
    ExpectNear(viewport::DirectionToCamera(after), {1, 0, 0});
    ExpectNear(UpOnScreen(after), {0, 0, 1});
}

TEST(CameraTest, ChangingTheProjectionKeepsTheSize) {
    CameraState flat = Looking({0, -1, 0}, {0, 0, 1});
    flat.parallelProjection = true;
    flat.parallelScale = 37.0;
    const double before = viewport::ModelPerPixel(flat, 600, ToVec(flat.focalPoint));
    const CameraState deep = viewport::WithPerspective(flat, true);
    EXPECT_FALSE(deep.parallelProjection);
    EXPECT_NEAR(viewport::ModelPerPixel(deep, 600, ToVec(deep.focalPoint)), before, 1.0e-9);
    const CameraState again = viewport::WithPerspective(deep, false);
    EXPECT_TRUE(again.parallelProjection);
    EXPECT_NEAR(again.parallelScale, 37.0, 1.0e-9);
}

TEST(CameraTest, StepsOfATurnGoAroundTheModel) {
    const CameraState front = Looking({0, -1, 0}, {0, 0, 1});
    for (const auto& to : {Looking({1, 0, 0}, {0, 0, 1}), Looking({0, 1, 0}, {0, 0, 1}), Looking({0, 0, 1}, {0, 1, 0}),
                           Looking({0, -1, 0}, {0, 0, -1}), front}) {
        EXPECT_EQ(viewport::CameraBetween(front, to, 1.0), to);
        const CameraState half = viewport::CameraBetween(front, to, 0.5);
        EXPECT_NEAR(Distance(half), Distance(front), 1.0e-9);
        // Half way, both ends are equally far.
        const Vec3 way = viewport::DirectionToCamera(half);
        const Vec3 a = viewport::DirectionToCamera(front);
        const Vec3 b = viewport::DirectionToCamera(to);
        EXPECT_NEAR(way.x * a.x + way.y * a.y + way.z * a.z, way.x * b.x + way.y * b.y + way.z * b.z, 1.0e-9);
        const auto almost = viewport::CameraBetween(front, to, 1.0 - 1.0e-9);
        ExpectNear(ToVec(almost.position), ToVec(to.position), 1.0e-5);
        ExpectNear(UpOnScreen(almost), UpOnScreen(to), 1.0e-6);
    }
}

TEST(CameraTest, EveryZoneOfTheCubeIsItsOwnNearest) {
    const CubeFrame turned{{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}};
    int zones = 0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            for (int z = -1; z <= 1; ++z) {
                const CubeZone zone{x, y, z};
                if (zone.IsNone()) {
                    continue;
                }
                ++zones;
                for (const auto& frame : {kFrame, turned}) {
                    const auto nearest = viewport::FindNearestZone(viewport::DirectionOf(zone, frame), frame);
                    EXPECT_EQ(nearest.zone, zone);
                    EXPECT_NEAR(nearest.angle, 0.0, 1.0e-7);
                }
            }
        }
    }
    EXPECT_EQ(zones, 26);
}

TEST(CameraTest, TurnsKeepTheModelUprightOrRollAsLittleAsPossible) {
    const CameraState home = Looking({1, -1, 0.8}, {0, 0, 1});
    ExpectNear(viewport::UpAfterTurn(home, {0, -1, 0}, kFrame, true), {0, 0, 1});
    ExpectNear(viewport::UpAfterTurn(home, {0, 0, 1}, kFrame, true), {0, 1, 0});
    ExpectNear(viewport::UpAfterTurn(home, {0, 0, -1}, kFrame, true), {0, -1, 0});
    // From the right side the top tips towards the viewer, so the left side goes up.
    const CameraState right = Looking({1, 0, 0}, {0, 0, 1});
    ExpectNear(viewport::UpAfterTurn(right, {0, 0, 1}, kFrame, true), {-1, 0, 0});
    // Lying on its side, the model stays that way only when it need not be upright.
    const CameraState lying = Looking({0, -1, 0}, {1, 0, 0});
    ExpectNear(viewport::UpAfterTurn(lying, {0, 0, 1}, kFrame, false), {1, 0, 0});
    ExpectNear(viewport::UpAfterTurn(lying, {1, 0, 0}, kFrame, true), {0, 0, 1});
}

TEST(CameraTest, FrontAndTopOfTheCubeFollowTheView) {
    const auto front = viewport::FrameWithFront(Looking({1, 0.002, 0}, {0, 0, 1}));
    EXPECT_TRUE(viewport::SameFrame(front, {{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}}));
    const auto top = viewport::FrameWithTop(Looking({0, -1, 0}, {0, 0, 1}));
    EXPECT_TRUE(viewport::SameFrame(top, {{1, 0, 0}, {0, 0, 1}, {0, -1, 0}}));
    // A slanted view is taken as it is.
    const CameraState slanted = Looking({1, -1, 0.8}, {0, 0, 1});
    const auto frame = viewport::FrameWithFront(slanted);
    EXPECT_EQ(viewport::FaceInView(slanted, frame), (CubeZone{0, -1, 0}));
    ExpectNear(frame.up, UpOnScreen(slanted));
}

TEST(CameraTest, FittingCameraShowsEveryPointWithoutTurning) {
    std::vector<Vec3> corners;
    for (int i = 0; i < 8; ++i) {
        corners.push_back({i & 1 ? 90.0 : 10.0, i & 2 ? 70.0 : -30.0, i & 4 ? 40.0 : 0.0});
    }
    for (const bool perspective : {true, false}) {
        const CameraState before = viewport::WithPerspective(Looking({1, -1, 0.8}, {0, 0, 1}), perspective);
        const CameraState after = viewport::FittingCamera(before, corners, 800.0 / 600.0, 0.8);
        ExpectNear(viewport::DirectionToCamera(after), viewport::DirectionToCamera(before));
        ExpectNear(UpOnScreen(after), UpOnScreen(before));
        double widest = 0.0;
        for (const Vec3& corner : corners) {
            const auto at = viewport::ProjectToScreen(after, 800, 600, corner);
            ASSERT_TRUE(at);
            widest = std::max({widest, std::abs(at->x / 400.0 - 1.0), std::abs(at->y / 300.0 - 1.0)});
        }
        EXPECT_NEAR(widest, 0.8, 1.0e-6) << perspective;
    }
    const CameraState same = viewport::FittingCamera(CameraState{}, {}, 1.0, 0.8);
    EXPECT_EQ(same.position, CameraState{}.position);
}

TEST(CameraTest, PointOnPlaneIsWhereThePointShows) {
    kernel::Plane3 plane;
    plane.origin = {10, 20, 30};
    plane.normal = {0, -1, 0};
    const Vec3 point{25, 20, 12};
    for (const bool perspective : {true, false}) {
        const CameraState camera = viewport::WithPerspective(Looking({1, -1, 0.8}, {0, 0, 1}), perspective);
        const auto at = viewport::ProjectToScreen(camera, 800, 600, point);
        ASSERT_TRUE(at);
        const auto found = viewport::PointOnPlane(camera, 800, 600, *at, plane);
        ASSERT_TRUE(found);
        ExpectNear(*found, point, 1.0e-6);
        const CameraState fromTheSide = viewport::WithPerspective(Looking({1, 0, 0}, {0, 0, 1}), perspective);
        EXPECT_FALSE(viewport::PointOnPlane(fromTheSide, 800, 600, {400, 300}, plane));
    }
}
