#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/measure.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <functional>
#include <numbers>

using namespace spark3d::kernel;

namespace {

constexpr double kPi = std::numbers::pi;
using Kind = MeasuredItem::Kind;

/// A block of 100 x 60 x 40 mm with two upright holes of 10 and 20 mm, 50 mm apart.
Shape Plate() {
    const auto block = KernelAdapter::MakeBox(100, 60, 40);
    const auto small = KernelAdapter::MakeCylinder(5, 60, {{25, 30, -10}, {0, 0, 1}});
    const auto large = KernelAdapter::MakeCylinder(10, 60, {{75, 30, -10}, {0, 0, 1}});
    const auto once = KernelAdapter::Boolean(block.value, small.value, BooleanOp::Cut);
    return KernelAdapter::Boolean(once.value, large.value, BooleanOp::Cut).value;
}

MeasuredItem Face(const Shape& body, const std::function<bool(const FaceInfo&)>& wanted) {
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (wanted(face)) {
            return {body, Kind::Face, face.index};
        }
    }
    ADD_FAILURE() << "no such face";
    return {};
}

MeasuredItem Edge(const Shape& body, const std::function<bool(const EdgeInfo&)>& wanted) {
    for (const auto& edge : KernelAdapter::EnumerateEdges(body)) {
        if (wanted(edge)) {
            return {body, Kind::Edge, edge.index};
        }
    }
    ADD_FAILURE() << "no such edge";
    return {};
}

bool IsTop(const FaceInfo& f) { return f.normal.z > 0.9; }
bool IsRound(const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder; }

TEST(MeasureTest, SizeOfABodyAndItsParts) {
    const Shape plate = Plate();
    const double holes = kPi * (25.0 + 100.0);
    const auto body = MeasureSize({plate});
    ASSERT_TRUE(body) << body.error;
    EXPECT_NEAR(*body.value.volume, (6000.0 - holes) * 40.0, 1.0e-3);
    EXPECT_NEAR(body.value.box->SizeX(), 100.0, 1.0e-3);
    EXPECT_FALSE(body.value.length);

    const auto top = MeasureSize(Face(plate, IsTop));
    ASSERT_TRUE(top) << top.error;
    EXPECT_NEAR(*top.value.area, 6000.0 - holes, 1.0e-3);
    EXPECT_NEAR(*top.value.perimeter, 320.0 + kPi * 30.0, 1.0e-3);

    const auto hole = MeasureSize(Face(plate, [](const auto& f) { return IsRound(f) && f.centroid.x < 50.0; }));
    EXPECT_NEAR(*hole.value.radius, 5.0, 1.0e-6);
    EXPECT_FALSE(hole.value.perimeter);

    const auto rim = MeasureSize(Edge(plate, [](const auto& e) { return e.radius > 9.0; }));
    EXPECT_NEAR(*rim.value.length, 20.0 * kPi, 1.0e-3);
    EXPECT_NEAR(*rim.value.radius, 10.0, 1.0e-6);
    EXPECT_FALSE(rim.value.arcDegrees);
}

TEST(MeasureTest, DistanceAndAngleBetweenFlatFaces) {
    const Shape plate = Plate();
    const auto top = Face(plate, IsTop);
    const auto bottom = Face(plate, [](const auto& f) { return f.normal.z < -0.9; });
    const auto side = Face(plate, [](const auto& f) { return f.normal.x > 0.9; });
    const auto apart = MeasureSeparation(top, bottom);
    ASSERT_TRUE(apart) << apart.error;
    EXPECT_NEAR(apart.value.distance, 40.0, 1.0e-6);
    EXPECT_NEAR(apart.value.from.z - apart.value.to.z, 40.0, 1.0e-6);
    EXPECT_NEAR(*apart.value.angleDegrees, 0.0, 1.0e-6);
    EXPECT_FALSE(apart.value.centerDistance);

    const auto corner = MeasureSeparation(top, side);
    EXPECT_NEAR(corner.value.distance, 0.0, 1.0e-6);
    EXPECT_NEAR(*corner.value.angleDegrees, 90.0, 1.0e-6);
}

TEST(MeasureTest, HolesHaveACenterDistance) {
    const Shape plate = Plate();
    const auto left = Face(plate, [](const auto& f) { return IsRound(f) && f.centroid.x < 50.0; });
    const auto right = Face(plate, [](const auto& f) { return IsRound(f) && f.centroid.x > 50.0; });
    const auto walls = MeasureSeparation(left, right);
    ASSERT_TRUE(walls) << walls.error;
    EXPECT_NEAR(walls.value.distance, 35.0, 1.0e-6);
    EXPECT_NEAR(*walls.value.centerDistance, 50.0, 1.0e-6);
    EXPECT_NEAR(*walls.value.angleDegrees, 0.0, 1.0e-6);

    const auto rim = Edge(plate, [](const auto& e) { return e.radius > 9.0 && e.center.z > 39.0; });
    EXPECT_NEAR(*MeasureSeparation(left, rim).value.centerDistance, 50.0, 1.0e-6);
    // The rim lies in the top face.
    EXPECT_NEAR(*MeasureSeparation(rim, Face(plate, IsTop)).value.angleDegrees, 0.0, 1.0e-6);
}

TEST(MeasureTest, ALineAndAPlane) {
    const Shape plate = Plate();
    const auto upright = Edge(plate, [](const auto& e) {
        return e.curveType == EdgeCurveType::Line && e.start.x == e.end.x && e.start.y == e.end.y && e.start.x < 1.0;
    });
    const auto top = Face(plate, IsTop);
    const auto side = Face(plate, [](const auto& f) { return f.normal.x > 0.9; });
    EXPECT_NEAR(*MeasureSeparation(upright, top).value.angleDegrees, 90.0, 1.0e-6);
    const auto across = MeasureSeparation(upright, side);
    EXPECT_NEAR(*across.value.angleDegrees, 0.0, 1.0e-6);
    EXPECT_NEAR(across.value.distance, 100.0, 1.0e-6);
}

TEST(MeasureTest, TwoBodiesAndMissingParts) {
    const auto nearBox = KernelAdapter::MakeBox(10, 10, 10);
    const auto farBox = KernelAdapter::MakeBox(10, 10, 10, {30, 0, 0});
    const auto gap = MeasureSeparation({nearBox.value}, {farBox.value});
    ASSERT_TRUE(gap) << gap.error;
    EXPECT_NEAR(gap.value.distance, 20.0, 1.0e-6);
    EXPECT_FALSE(gap.value.angleDegrees);
    EXPECT_FALSE(MeasureSize({nearBox.value, Kind::Face, 99}));
    EXPECT_FALSE(MeasureSeparation({nearBox.value}, {}));
}

TEST(MeasureTest, SplineOutlinesHaveTheirTrueVolume) {
    // A circle of 20 mm, 50 mm from the axis, drawn as a spline through many points.
    ProfileCurve round{SketchCurveKind::Spline, {}};
    for (int i = 0; i < 40; ++i) {
        const double angle = 2.0 * kPi * i / 40;
        round.points.push_back({50.0 + 20.0 * std::cos(angle), 20.0 * std::sin(angle)});
    }
    round.points.push_back(round.points.front());
    const auto bottom = MakeProfileFaces({round}, {});
    const auto top = MakeProfileFaces({round}, {{0, 0, 80}, {0, 0, 1}, {1, 0, 0}});
    ASSERT_TRUE(bottom && top);
    const double area = kPi * 400.0;
    const double around = 40.0 * kPi;

    const auto check = [](const char* name, const Result<Shape>& body, double volume, double surface) {
        ASSERT_TRUE(body) << name << ": " << body.error;
        const auto size = MeasureSize({body.value});
        ASSERT_TRUE(size) << name << ": " << size.error;
        EXPECT_NEAR(*size.value.volume / volume, 1.0, 1.0e-4) << name;
        EXPECT_NEAR(*size.value.area / surface, 1.0, 1.0e-4) << name;
        EXPECT_NEAR(KernelAdapter::ComputeVolume(body.value).value / volume, 1.0, 1.0e-4) << name;
        EXPECT_NEAR(KernelAdapter::ComputeSurfaceArea(body.value).value / surface, 1.0, 1.0e-4) << name;
    };
    check("extruded", ExtrudeFaces(bottom.value, {0, 0, 80}), area * 80.0, 2.0 * area + around * 80.0);
    check("lofted", LoftSections({bottom.value, top.value}, true), area * 80.0, 2.0 * area + around * 80.0);
    // Pappus: the center of the outline travels 2 * pi * 50 mm.
    check("revolved", RevolveFaces(bottom.value, {{0, 0, 0}, {0, 1, 0}}, 360.0), area * 100.0 * kPi,
          around * 100.0 * kPi);
}

} // namespace

TEST(MeasureTest, CopiesMeasureTheSame) {
    const auto plate = Plate();
    const auto hole = Face(plate, [](const FaceInfo& face) { return face.surfaceType == FaceSurfaceType::Cylinder; });
    const auto copy = CopyForMeasuring(hole);
    ASSERT_TRUE(copy) << copy.error;
    EXPECT_EQ(copy.value.kind, Kind::Face);
    EXPECT_NEAR(*MeasureSize(copy.value).value.area, *MeasureSize(hole).value.area, 1.0e-6);
    EXPECT_NEAR(*MeasureSize(copy.value).value.radius, *MeasureSize(hole).value.radius, 1.0e-9);
    EXPECT_FALSE(CopyForMeasuring({plate, Kind::Edge, 9999}));
    EXPECT_FALSE(CopyForMeasuring({}));
}
