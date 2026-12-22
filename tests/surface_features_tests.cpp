// Surfaces from sketches, faces and edges, and what can be done with them.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/surface_features.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

using namespace spark3d::kernel;

namespace {

constexpr double kPi = std::numbers::pi;
const Plane3 kGround{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};

ProfileCurve Line(Vec2 a, Vec2 b) {
    return {SketchCurveKind::Line, {a, b}, 0.0};
}
ProfileCurve Circle(Vec2 center, double radius) {
    return {SketchCurveKind::Circle, {center}, radius};
}
Shape Must(const Result<Shape>& result) {
    EXPECT_TRUE(result.ok) << result.error;
    return result.value;
}
double Area(const Shape& shape) {
    return KernelAdapter::ComputeSurfaceArea(shape).value;
}
double Volume(const Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}
int FaceCount(const Shape& shape) {
    return static_cast<int>(KernelAdapter::EnumerateFaces(shape).size());
}
int FaceAt(const Shape& shape, Vec3 at) {
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        if (std::hypot(face.centroid.x - at.x, face.centroid.y - at.y, face.centroid.z - at.z) < 1.0e-3) {
            return face.index;
        }
    }
    ADD_FAILURE() << "no such face";
    return -1;
}
/// The edges whose points all fulfil `test`.
template <typename Test>
std::vector<int> EdgesWhere(const Shape& shape, const Test& test) {
    std::vector<int> found;
    for (const auto& edge : KernelAdapter::EnumerateEdges(shape)) {
        if (test(edge.start) && test(edge.end) && test(edge.midpoint)) {
            found.push_back(edge.index);
        }
    }
    return found;
}
Shape Plate(double width, double length) {
    const auto lines = Must(MakeLines({Line({0, 0}, {width, 0})}, kGround));
    return Must(ExtrudeLines(lines, {0, length, 0}));
}

} // namespace

TEST(SurfaceFeaturesTest, SketchLinesBecomeSurfaces) {
    const auto corner = Must(MakeLines({Line({0, 0}, {30, 0}), Line({30, 0}, {30, 20})}, kGround));
    const auto wall = Must(ExtrudeLines(corner, {0, 0, 10}));
    EXPECT_NEAR(Area(wall), 500.0, 1.0e-6);
    EXPECT_EQ(FaceCount(wall), 2);
    EXPECT_EQ(CountConnectedParts(wall), 1);
    EXPECT_EQ(KernelAdapter::Validate(wall).solidCount, 0);

    const auto side = Must(MakeLines({Line({10, 0}, {10, 25})}, kGround));
    EXPECT_NEAR(Area(Must(RevolveLines(side, {{0, 0, 0}, {0, 1, 0}}, 360.0))), 2 * kPi * 10 * 25, 1.0e-4);
    EXPECT_NEAR(Area(Must(RevolveLines(side, {{0, 0, 0}, {0, 1, 0}}, 90.0))), 0.5 * kPi * 10 * 25, 1.0e-4);

    const Plane3 upright{{0, 0, 0}, {0, 1, 0}, {1, 0, 0}};
    const auto path = Must(MakePath({Line({0, 0}, {0, 40})}, kGround));
    const auto gutter = Must(SweepLines(Must(MakeLines({Line({-5, 0}, {5, 0})}, upright)), path, SweepOrientation::FollowPath));
    EXPECT_NEAR(Area(gutter), 400.0, 1.0e-4);
}

TEST(SurfaceFeaturesTest, LoftJoinsOpenLinesOrLoops) {
    Plane3 above = kGround;
    above.origin.z = 30.0;
    const auto low = Must(MakeLines({Circle({0, 0}, 20)}, kGround));
    const auto high = Must(MakeLines({Circle({0, 0}, 10)}, above));
    EXPECT_NEAR(Area(Must(LoftLines({low, high}, true))), kPi * 30 * std::hypot(10.0, 30.0), 0.01);
    const auto line = Must(MakeLines({Line({0, 0}, {50, 0})}, above));
    EXPECT_NE(LoftLines({low, line}, true).error.find("all open or all closed"), std::string::npos);
    const auto flat = Must(MakeLines({Line({0, 0}, {50, 0})}, kGround));
    EXPECT_NEAR(Area(Must(LoftLines({flat, line}, false))), 1500.0, 1.0e-3);
}

TEST(SurfaceFeaturesTest, OffsetKeepsFacesTogether) {
    const auto box = Must(KernelAdapter::MakeBox(40, 30, 20));
    const std::vector<int> two{FaceAt(box, {20, 15, 20}), FaceAt(box, {40, 15, 10})};
    EXPECT_NEAR(Area(Must(OffsetFaces(box, two, 0.0))), 1200.0 + 600.0, 1.0e-3);
    const auto moved = Must(OffsetFaces(box, two, 5.0));
    EXPECT_NEAR(Area(moved), 45.0 * 30.0 + 25.0 * 30.0, 1.0e-2);
    EXPECT_EQ(CountConnectedParts(moved), 1);
    const std::vector<int> apart{FaceAt(box, {20, 15, 20}), FaceAt(box, {20, 15, 0})};
    EXPECT_NE(OffsetFaces(box, apart, 1.0).error.find("shared edges"), std::string::npos);
}

TEST(SurfaceFeaturesTest, ThickenTakesSeveralFacesAndBothSides) {
    const auto box = Must(KernelAdapter::MakeBox(40, 30, 20));
    const std::vector<int> two{FaceAt(box, {20, 15, 20}), FaceAt(box, {40, 15, 10})};
    const auto angle = Must(ThickenFaces(box, two, 2.0, false));
    EXPECT_EQ(KernelAdapter::Validate(angle).solidCount, 1);
    EXPECT_NEAR(Volume(angle), 30.0 * (42.0 * 22.0 - 40.0 * 20.0), 0.01);
    const auto plate = Must(ThickenFaces(box, {two.front()}, 2.0, true));
    EXPECT_NEAR(Volume(plate), 40.0 * 30.0 * 2.0, 1.0e-3);
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(plate).value.max.z, 21.0, 1.0e-3);
}

TEST(SurfaceFeaturesTest, RuledSurfaceStandsOnEdges) {
    const auto plate = Plate(50, 30);
    const auto rim = EdgesWhere(plate, [](const Vec3& p) { return std::abs(p.y) < 1.0e-6; });
    ASSERT_EQ(rim.size(), 1u);
    RuledSpec spec;
    const auto up = Must(RuledFromEdges(plate, rim, spec));
    EXPECT_NEAR(Area(up), 500.0, 1.0e-4);
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(up).value.SizeZ(), 10.0, 1.0e-3);
    spec.angleDegrees = 90.0;
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(Must(RuledFromEdges(plate, rim, spec))).value.min.y, -10.0, 1.0e-3);
    spec.alongDirection = true;
    spec.direction = {1, 0, 0};
    EXPECT_NE(RuledFromEdges(plate, rim, spec).error.find("another direction"), std::string::npos);

    // A collar around a cylinder, and a cone below 45 degrees
    const auto pin = Must(KernelAdapter::MakeCylinder(10, 20));
    const auto top = EdgesWhere(pin, [](const Vec3& p) { return std::abs(p.z - 20.0) < 1.0e-6; });
    ASSERT_EQ(top.size(), 1u);
    RuledSpec ring;
    ring.length = 5.0;
    const double flat = kPi * (225.0 - 100.0);
    const double tube = 2 * kPi * 10 * 5;
    const double one = Area(Must(RuledFromEdges(pin, top, ring)));
    ring.otherFace = true;
    const double other = Area(Must(RuledFromEdges(pin, top, ring)));
    EXPECT_NEAR(std::max(one, other), flat, 1.0e-3);
    EXPECT_NEAR(std::min(one, other), tube, 1.0e-3);
}

TEST(SurfaceFeaturesTest, ExtendGoesOnAtTheChosenEdges) {
    const auto plate = Plate(50, 30);
    const auto rim = EdgesWhere(plate, [](const Vec3& p) { return std::abs(p.y) < 1.0e-6; });
    const auto longer = Must(ExtendAtEdges(plate, rim, 10.0));
    EXPECT_NEAR(Area(longer), 50.0 * 40.0, 1.0e-3);
    EXPECT_EQ(FaceCount(longer), 1);
    const auto all = EdgesWhere(plate, [](const Vec3&) { return true; });
    ASSERT_EQ(all.size(), 4u);
    EXPECT_NEAR(Area(Must(ExtendAtEdges(plate, all, 10.0))), 70.0 * 50.0, 1.0e-3);

    const auto tube = Must(ExtrudeLines(Must(MakeLines({Circle({0, 0}, 10)}, kGround)), {0, 0, 20}));
    const auto top = EdgesWhere(tube, [](const Vec3& p) { return std::abs(p.z - 20.0) < 1.0e-6; });
    EXPECT_NEAR(Area(Must(ExtendAtEdges(tube, top, 5.0))), 2 * kPi * 10 * 25, 1.0e-3);
    const auto seam = EdgesWhere(tube, [](const Vec3& p) { return std::abs(p.x - 10.0) < 1.0e-6; });
    ASSERT_EQ(seam.size(), 1u);
    EXPECT_NE(ExtendAtEdges(tube, seam, 5.0).error.find("open edges"), std::string::npos);
    EXPECT_NE(ExtendAtEdges(Must(KernelAdapter::MakeBox(10, 10, 10)), {0}, 5.0).error.find("not of a solid"), std::string::npos);
}

TEST(SurfaceFeaturesTest, PatchFillsALoopAndCanGoOnSmoothly) {
    const auto box = Must(KernelAdapter::MakeBox(40, 30, 20));
    const auto top = EdgesWhere(box, [](const Vec3& p) { return std::abs(p.z - 20.0) < 1.0e-6; });
    ASSERT_EQ(top.size(), 4u);
    EXPECT_NEAR(Area(Must(PatchEdges(box, top, false))), 1200.0, 1.0e-3);
    EXPECT_NE(PatchEdges(box, {top[0], top[1]}, false).error.find("closed loop"), std::string::npos);

    const auto tube = Must(ExtrudeLines(Must(MakeLines({Circle({0, 0}, 10)}, kGround)), {0, 0, 20}));
    const auto rim = EdgesWhere(tube, [](const Vec3& p) { return std::abs(p.z - 20.0) < 1.0e-6; });
    EXPECT_NEAR(Area(Must(PatchEdges(tube, rim, false))), kPi * 100.0, 1.0e-3);
    EXPECT_FALSE(PatchEdges(tube, rim, true).ok) << "a patch cannot leave the rim at a right angle to its middle";

    const auto side = Must(MakeLines({Line({20, 0}, {10, 5})}, kGround));
    const auto cone = Must(RevolveLines(side, {{0, 0, 0}, {0, 1, 0}}, 360.0));
    const auto little = EdgesWhere(cone, [](const Vec3& p) { return std::abs(p.y - 5.0) < 1.0e-6; });
    ASSERT_EQ(little.size(), 1u);
    const auto dome = PatchEdges(cone, little, true);
    ASSERT_TRUE(dome.ok) << dome.error;
    EXPECT_GT(KernelAdapter::ComputeBoundingBox(dome.value).value.max.y, 6.0) << "it bulges on from the wall";
}

TEST(SurfaceFeaturesTest, TrimKeepsEitherSide) {
    const auto plate = Plate(50, 30);
    const auto box = Must(TranslateShape(Must(KernelAdapter::MakeBox(20, 100, 100)), {-5, -20, -20}));
    EXPECT_NEAR(Area(Must(TrimWith(plate, box, false))), 35.0 * 30.0, 1.0e-3);
    EXPECT_NEAR(Area(Must(TrimWith(plate, box, true))), 15.0 * 30.0, 1.0e-3);

    const Plane3 upright{{0, 0, 0}, {0, 1, 0}, {1, 0, 0}};
    const auto line = Must(MakeLines({Line({20, -30}, {20, 30})}, upright));
    const auto wall = Must(TranslateShape(Must(ExtrudeLines(line, {0, 100, 0})), {0, -20, 0}));
    const double one = Area(Must(TrimWith(plate, wall, false)));
    const double other = Area(Must(TrimWith(plate, wall, true)));
    EXPECT_NEAR(std::min(one, other), 20.0 * 30.0, 1.0e-3);
    EXPECT_NEAR(std::max(one, other), 30.0 * 30.0, 1.0e-3);

    const auto away = Must(TranslateShape(wall, {500, 0, 0}));
    EXPECT_FALSE(TrimWith(plate, away, false).ok && TrimWith(plate, away, true).ok);
    EXPECT_FALSE(TrimWith(box, wall, false).ok);
}

TEST(SurfaceFeaturesTest, ReplacedFaceTakesTheShapeOfTheSurface) {
    const auto box = Must(KernelAdapter::MakeBox(40, 30, 20));
    const int top = FaceAt(box, {20, 15, 20});
    // A slope from 20 mm to 30 mm across the box, and one that starts below the old face
    const Plane3 front{{0, -10, 0}, {0, -1, 0}, {1, 0, 0}};
    const auto slope = [&](double low, double high) {
        return Must(ExtrudeLines(Must(MakeLines({Line({-10, low - (high - low) / 4}, {50, high + (high - low) / 4})}, front)), {0, 60, 0}));
    };
    EXPECT_NEAR(Volume(Must(ReplaceFaceWith(box, top, slope(20, 30)))), 40.0 * 30.0 * 25.0, 1.0e-2);
    EXPECT_NEAR(Volume(Must(ReplaceFaceWith(box, top, slope(10, 30)))), 40.0 * 30.0 * 20.0, 1.0e-2);
    const auto little = Must(ExtrudeLines(Must(MakeLines({Line({5, 30}, {15, 30})}, front)), {0, 60, 0}));
    EXPECT_NE(ReplaceFaceWith(box, top, little).error.find("reach past"), std::string::npos);
}
