// Surfaces from sketches, faces and edges, and what can be done with them.
#include "spark3d/kernel/curve_bends.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/surface_features.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <string>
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

TEST(SurfaceFeaturesTest, UntrimFillsOpeningsAndRestoresTheOutline) {
    const auto plate = Plate(50, 30);
    const auto post = [](double x, double y) {
        return Must(KernelAdapter::MakeCylinder(4, 40, {{x, y, -20}, {0, 0, 1}}));
    };
    const auto pierced = Must(TrimWith(Must(TrimWith(plate, post(12, 15), false)), post(30, 15), false));
    ASSERT_NEAR(Area(pierced), 1500.0 - 2 * kPi * 16, 1.0e-3);
    EXPECT_NEAR(Area(Must(Untrim(pierced, {{0}, {}, false}))), 1500.0, 1.0e-3);
    const auto rim = EdgesWhere(pierced, [](const Vec3& p) { return std::hypot(p.x - 12, p.y - 15) < 4.01; });
    ASSERT_FALSE(rim.empty());
    EXPECT_NEAR(Area(Must(Untrim(pierced, {{}, {rim.front()}, false}))), 1500.0 - kPi * 16, 1.0e-3) << "only that hole";
    EXPECT_FALSE(Untrim(plate, {{0}, {}, false}).ok) << "nothing is cut away";
    EXPECT_FALSE(Untrim(plate, {{}, {}, false}).ok);

    // A disk goes back to the square around it, also when it was turned over and moved.
    const auto disk = Must(TranslateShape(Must(TurnOver(Must(TrimWith(plate, post(25, 15), true)))), {100, 0, 5}));
    ASSERT_NEAR(Area(disk), kPi * 16, 1.0e-3);
    const auto square = Must(Untrim(disk, {{0}, {}, true}));
    EXPECT_NEAR(Area(square), 64.0, 1.0e-3);
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(square).value.min.x, 121.0, 1.0e-3);
    EXPECT_NEAR(KernelAdapter::EnumerateFaces(square).front().normal.z, KernelAdapter::EnumerateFaces(disk).front().normal.z, 1.0e-9);

    // A hole in the side of a tube, and a face that others hold on to
    const auto tube = Must(ExtrudeLines(Must(MakeLines({Circle({0, 0}, 20)}, kGround)), {0, 0, 50}));
    const auto drill = Must(KernelAdapter::MakeCylinder(5, 60, {{0, 0, 25}, {0, 1, 0}}));
    const auto drilled = Must(TrimWith(tube, drill, false));
    ASSERT_LT(Area(drilled), 2 * kPi * 20 * 50 - 70);
    EXPECT_NEAR(Area(Must(Untrim(drilled, {{0}, {}, false}))), 2 * kPi * 20 * 50, 0.01);
    const auto corner = Must(ExtrudeLines(Must(MakeLines({Line({0, 0}, {30, 0}), Line({30, 0}, {30, 20})}, kGround)), {0, 0, 10}));
    EXPECT_NE(Untrim(corner, {{0}, {}, true}).error.find("Unstitch"), std::string::npos);
    EXPECT_FALSE(Untrim(Must(KernelAdapter::MakeBox(10, 10, 10)), {{0}, {}, false}).ok);
}

TEST(SurfaceFeaturesTest, UntrimFindsTheFormerEndOfAFreeSurface) {
    const Plane3 upright{{0, 0, 0}, {0, 1, 0}, {1, 0, 0}};
    const auto wave = Must(MakeLines({{SketchCurveKind::Spline, {{0, 0}, {15, 6}, {30, -4}, {50, 3}}, 0.0}}, upright));
    const auto whole = Must(ExtrudeLines(wave, {0, 40, 0}));
    const auto box = Must(TranslateShape(Must(KernelAdapter::MakeBox(20, 100, 100)), {40, -20, -50}));
    const auto part = Must(TrimWith(whole, box, false));
    ASSERT_LT(Area(part), Area(whole) - 300);
    EXPECT_NEAR(Area(Must(Untrim(part, {{0}, {}, true}))), Area(whole), 0.01);
}

TEST(SurfaceFeaturesTest, UnstitchTakesFacesOff) {
    const auto box = Must(KernelAdapter::MakeBox(10, 20, 30));
    const auto parts = Unstitch(box, {FaceAt(box, {5, 10, 30})}, false);
    ASSERT_TRUE(parts.ok) << parts.error;
    ASSERT_EQ(parts.value.size(), 2u);
    EXPECT_EQ(FaceCount(parts.value[0]), 5);
    EXPECT_EQ(CountConnectedParts(parts.value[0]), 1);
    EXPECT_NEAR(Area(parts.value[1]), 200.0, 1.0e-6);
    EXPECT_EQ(KernelAdapter::Validate(parts.value[0]).solidCount, 0);

    const std::vector<int> all{0, 1, 2, 3, 4, 5};
    EXPECT_EQ(Unstitch(box, all, true).value.size(), 6u);
    const auto shell = Unstitch(box, all, false);
    ASSERT_EQ(shell.value.size(), 1u) << "a solid becomes one surface";
    EXPECT_FALSE(Unstitch(shell.value[0], all, false).ok) << "nothing changes";
    // Two opposite faces off leave a ring in one part, and are two parts themselves.
    EXPECT_EQ(Unstitch(box, {FaceAt(box, {5, 10, 30}), FaceAt(box, {5, 10, 0})}, false).value.size(), 3u);
    const auto again = KernelAdapter::StitchSurfaces(Unstitch(box, all, true).value, 1.0e-3, true);
    ASSERT_TRUE(again.ok) << again.error;
    EXPECT_NEAR(Volume(again.value), 6000.0, 1.0e-6);
    EXPECT_FALSE(Unstitch(Plate(50, 30), {0}, true).ok);
    EXPECT_FALSE(Unstitch(box, {}, true).ok);
}

TEST(SurfaceFeaturesTest, ATurnedSurfaceGrowsToTheOtherSide) {
    const auto plate = Plate(50, 30);
    const auto turned = Must(TurnOver(plate));
    const auto up = KernelAdapter::EnumerateFaces(plate).front().normal;
    const auto down = KernelAdapter::EnumerateFaces(turned).front().normal;
    EXPECT_NEAR(up.z, -down.z, 1.0e-9);
    const auto one = KernelAdapter::ComputeBoundingBox(Must(ThickenFaces(plate, {0}, 5, false))).value;
    const auto other = KernelAdapter::ComputeBoundingBox(Must(ThickenFaces(turned, {0}, 5, false))).value;
    EXPECT_NEAR(one.min.z, -other.max.z, 1.0e-3);
    EXPECT_FALSE(TurnOver(Must(KernelAdapter::MakeBox(10, 10, 10))).ok);
}

TEST(CurveBendsTest, BendsFollowTheCurve) {
    const auto arc = Must(MakeLines({Circle({5, 0}, 20)}, kGround));
    const auto round = FollowBends(arc, {}, 40);
    ASSERT_TRUE(round.ok) << round.error;
    ASSERT_EQ(round.value.size(), 1u);
    ASSERT_EQ(round.value[0].points.size(), 41u);
    for (std::size_t i = 0; i < 41; ++i) {
        const auto& at = round.value[0].points[i];
        const auto& toward = round.value[0].toward[i];
        EXPECT_NEAR(round.value[0].bends[i], 0.05, 1.0e-9);
        EXPECT_NEAR(at.x + 20 * toward.x, 5.0, 1.0e-6) << "to the center";
    }
    const auto box = Must(KernelAdapter::MakeBox(10, 10, 10));
    const auto straight = FollowBends(box, {3}, 10);
    ASSERT_EQ(straight.value.size(), 1u);
    EXPECT_EQ(straight.value[0].bends[5], 0.0);
    EXPECT_EQ(FollowBends(box, {}, 10).value.size(), 12u);
    EXPECT_FALSE(FollowBends(box, {99}, 10).ok);
    EXPECT_FALSE(FollowBends({}, {}, 10).ok);
}
