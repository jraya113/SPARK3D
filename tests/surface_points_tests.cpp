// Faces that are bent by their control points.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "spark3d/kernel/surface_points.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using namespace spark3d::kernel;

namespace {

constexpr double kPi = std::numbers::pi;

Shape Must(const Result<Shape>& result) {
    EXPECT_TRUE(result.ok) << result.error;
    return result.value;
}
/// A flat surface from the origin to 60 along X and 40 along Y.
Shape Plate() {
    const Plane3 ground{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};
    return Must(ExtrudeLines(Must(MakeLines({{SketchCurveKind::Line, {{0, 0}, {60, 0}}, 0.0}}, ground)), {0, 40, 0}));
}
ControlPoints Points(const Shape& body, int face, const PointNet& net) {
    auto points = ControlPointsOf(body, face, net);
    EXPECT_TRUE(points.ok) << points.error;
    return points.value;
}
int FaceTowards(const Shape& body, Vec3 way) {
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (face.surfaceType == FaceSurfaceType::Plane && face.normal.x * way.x + face.normal.y * way.y + face.normal.z * way.z > 0.99) {
            return face.index;
        }
    }
    ADD_FAILURE() << "no such face";
    return 0;
}
double Volume(const Shape& body) {
    return KernelAdapter::ComputeVolume(body).value;
}
double Area(const Shape& body) {
    return KernelAdapter::ComputeSurfaceArea(body).value;
}
BoundingBox Box(const Shape& body) {
    return KernelAdapter::ComputeBoundingBox(body).value;
}
/// The points that move by themselves, all by the same offset.
std::vector<PointMove> All(const ControlPoints& net, Vec3 offset) {
    std::vector<PointMove> moves;
    for (const auto& p : net.points) {
        if (p.moves) {
            moves.push_back({p.row, p.column, offset});
        }
    }
    return moves;
}

} // namespace

TEST(SurfacePointsTest, TheNetCoversTheFace) {
    const Shape plate = Plate();
    const auto net = Points(plate, 0, {5, 7, BorderHold::InPlace});
    ASSERT_EQ(net.points.size(), 35u);
    EXPECT_FALSE(net.closedAcross);
    EXPECT_EQ(std::ranges::count(net.points, true, &ControlPoint::moves), 15);
    double farX = 0.0;
    double farY = 0.0;
    for (const auto& p : net.points) {
        farX = std::max(farX, p.at.x);
        farY = std::max(farY, p.at.y);
        EXPECT_NEAR(std::abs(p.normal.z), 1.0, 1.0e-9);
    }
    EXPECT_NEAR(farX, 60.0, 1.0e-6);
    EXPECT_NEAR(farY, 40.0, 1.0e-6);
    EXPECT_EQ(std::ranges::count(Points(plate, 0, {6, 6, BorderHold::Tangent}).points, true, &ControlPoint::moves), 4);
    EXPECT_EQ(std::ranges::count(Points(plate, 0, {6, 6, BorderHold::Free}).points, true, &ControlPoint::moves), 36);
}

TEST(SurfacePointsTest, AllPointsTogetherMoveTheWholeFace) {
    const Shape plate = Plate();
    const PointNet net{4, 5, BorderHold::Free};
    const Shape moved = Must(MoveControlPoints(plate, 0, net, All(Points(plate, 0, net), {1, 2, 3})));
    EXPECT_NEAR(Area(moved), 2400.0, 1.0e-6);
    EXPECT_NEAR(Box(moved).min.x, 1.0, 1.0e-4);
    EXPECT_NEAR(Box(moved).min.y, 2.0, 1.0e-4);
    EXPECT_NEAR(Box(moved).max.z, 3.0, 1.0e-4);
}

TEST(SurfacePointsTest, OnePointPullsOnlyItsSurroundings) {
    const Shape plate = Plate();
    const PointNet net{9, 9, BorderHold::InPlace};
    const Shape bump = Must(MoveControlPoints(plate, 0, net, {{4, 4, {0, 0, 10}}}));
    // The cubic net gives the middle 2/3 of the way in each direction.
    EXPECT_NEAR(Box(bump).max.z, 10.0 * 4.0 / 9.0, 0.02);
    EXPECT_NEAR(Box(bump).min.z, 0.0, 1.0e-4);
    EXPECT_NEAR(Box(bump).SizeX(), 60.0, 1.0e-4);
    EXPECT_GT(Area(bump), 2401.0);
    // Points that hold the border stay.
    EXPECT_NEAR(Area(Must(MoveControlPoints(plate, 0, net, {{0, 0, {0, 0, 10}}}))), 2400.0, 1.0e-9);
}

TEST(SurfacePointsTest, AFaceOfASolidKeepsItsNeighbors) {
    const Shape block = Must(KernelAdapter::MakeBox(60, 40, 20));
    const int top = FaceTowards(block, {0, 0, 1});
    const PointNet net{6, 6, BorderHold::Tangent};
    const auto points = Points(block, top, net);
    for (const auto& p : points.points) {
        EXPECT_NEAR(p.normal.z, 1.0, 1.0e-9);
    }
    const Shape domed = Must(MoveControlPoints(block, top, net, All(points, {0, 0, 6})));
    EXPECT_EQ(KernelAdapter::EnumerateFaces(domed).size(), 6u);
    EXPECT_GT(Volume(domed), 60.0 * 40.0 * 20.0 + 500.0);
    EXPECT_GT(Box(domed).max.z, 22.0);

    const PointNet loose{6, 6, BorderHold::Free};
    const auto refused = MoveControlPoints(block, top, loose, {{0, 2, {0, 0, 3}}});
    EXPECT_FALSE(refused.ok);
    EXPECT_NE(refused.error.find("joined"), std::string::npos) << refused.error;
    EXPECT_TRUE(MoveControlPoints(block, top, loose, {{2, 2, {0, 0, 3}}}).ok) << "a point in the middle doesn't reach the border";
}

TEST(SurfacePointsTest, TubesStayClosed) {
    const Shape can = Must(KernelAdapter::MakeCylinder(10, 40));
    int side = -1;
    for (const auto& face : KernelAdapter::EnumerateFaces(can)) {
        if (face.surfaceType == FaceSurfaceType::Cylinder) {
            side = face.index;
        }
    }
    const PointNet net{8, 7, BorderHold::InPlace};
    const auto points = Points(can, side, net);
    ASSERT_TRUE(points.closedAcross != points.closedAlong);
    ASSERT_TRUE(points.closedAcross);
    EXPECT_EQ(std::ranges::count(points.points, true, &ControlPoint::moves), 40);
    // Every point of the middle row outwards, which gives a belly.
    std::vector<PointMove> moves;
    for (const auto& p : points.points) {
        EXPECT_NEAR(p.normal.x * p.at.x + p.normal.y * p.at.y, 10.0, 1.0e-6);
        if (p.row == 3) {
            moves.push_back({p.row, p.column, {4 * p.normal.x, 4 * p.normal.y, 0}});
        }
    }
    const Shape belly = Must(MoveControlPoints(can, side, net, moves));
    EXPECT_EQ(KernelAdapter::EnumerateFaces(belly).size(), 3u);
    EXPECT_GT(Volume(belly), kPi * 100.0 * 40.0 + 300.0);
    // The same on all sides, so the net fits to the places where its points are shown.
    EXPECT_NEAR(Box(belly).max.x, -Box(belly).min.x, 0.05);
    EXPECT_NEAR(Box(belly).max.y, Box(belly).max.x, 0.05);
    // One point pulls out where it is.
    const auto& one = points.points[3 * 8 + 2];
    const Shape bump = Must(MoveControlPoints(can, side, net, {{3, 2, {6 * one.normal.x, 6 * one.normal.y, 0}}}));
    const auto box = Box(bump);
    EXPECT_NEAR(std::abs(one.normal.y), 1.0, 1.0e-6);
    EXPECT_GT(one.normal.y > 0 ? box.max.y : -box.min.y, 12.0);
    EXPECT_NEAR(box.max.x, -box.min.x, 0.05);
}

TEST(SurfacePointsTest, HolesAndTrimmedBordersGoAlong) {
    const Shape cutter = Must(KernelAdapter::MakeCylinder(8, 20, {{30, 20, -10}, {0, 0, 1}}));
    const Shape plate = Must(TrimWith(Plate(), cutter, false));
    ASSERT_NEAR(Area(plate), 2400.0 - 64.0 * kPi, 1.0e-6);
    const PointNet net{6, 6, BorderHold::InPlace};
    const Shape bent = Must(MoveControlPoints(plate, 0, net, All(Points(plate, 0, net), {0, 0, 9})));
    EXPECT_GT(Box(bent).max.z, 5.0);
    EXPECT_GT(Area(bent), 2400.0 - 64.0 * kPi);
    const auto edges = KernelAdapter::EnumerateEdges(bent);
    EXPECT_EQ(edges.size(), 5u);
    EXPECT_EQ(std::ranges::count_if(edges, [](const auto& edge) { return edge.start.z > 3.0; }), 1) << "the hole";
}

TEST(SurfacePointsTest, TheTopOfABallStaysAPoint) {
    const Shape ball = Must(KernelAdapter::MakeSphere(20));
    const PointNet net{8, 8, BorderHold::Free};
    const auto points = Points(ball, 0, net);
    EXPECT_EQ(std::ranges::count(points.points, true, &ControlPoint::moves), 8 * 4);
    const auto& p = points.points[4 * 8 + 1];
    const Shape pulled = Must(MoveControlPoints(ball, 0, net, {{4, 1, {5 * p.normal.x, 5 * p.normal.y, 5 * p.normal.z}}}));
    EXPECT_GT(Volume(pulled), Volume(ball) + 50.0);
}

TEST(SurfacePointsTest, RefusesWhatItCannotUse) {
    const Shape plate = Plate();
    EXPECT_FALSE(ControlPointsOf(plate, 3, {}).ok);
    EXPECT_FALSE(ControlPointsOf(plate, 0, {3, 6, BorderHold::Free}).ok);
    EXPECT_FALSE(ControlPointsOf({}, 0, {}).ok);
    EXPECT_FALSE(MoveControlPoints(plate, 0, {}, {{9, 0, {0, 0, 1}}}).ok);
}
