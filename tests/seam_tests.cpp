#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_options.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

// Round bodies close on themselves along a line, and nearly equal circles leave slivers. Both made wrong or refused shapes.
namespace {

using namespace spark3d::kernel;

constexpr double kPi = std::numbers::pi;

double Volume(const Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}

Shape Must(const Result<Shape>& made) {
    EXPECT_TRUE(made) << made.error;
    return made.value;
}

Shape Cylinder(double x, double y, double z, double radius, double height) {
    return Must(KernelAdapter::MakeCylinder(radius, height, Axis3{{x, y, z}, {0.0, 0.0, 1.0}}));
}

Shape Disc(double radius, double z) {
    ProfileCurve circle;
    circle.kind = SketchCurveKind::Circle;
    circle.points = {{0.0, 0.0}};
    circle.radius = radius;
    Plane3 plane;
    plane.origin = {0.0, 0.0, z};
    return Must(MakeProfileFaces({circle}, plane));
}

/// A knob with a domed top, whose line of closing lies at +X, and an upright groove in its side at this angle
struct Grooved {
    Shape body;
    std::vector<int> edges; // Of the groove
};

Grooved KnobWithGroove(double degrees) {
    const double x = 34.0 * std::cos(degrees * kPi / 180.0);
    const double y = 34.0 * std::sin(degrees * kPi / 180.0);
    // Half of the knob, with a hollow under its rim. The arc on top has its center beside the axis.
    Plane3 upright;
    upright.normal = {0.0, -1.0, 0.0};
    const auto line = [](Vec2 from, Vec2 to) { return ProfileCurve{SketchCurveKind::Line, {from, to}}; };
    const auto arc = [](Vec2 center, Vec2 from, Vec2 to) { return ProfileCurve{SketchCurveKind::Arc, {center, from, to}}; };
    const Shape half = Must(MakeProfileFaces(
        {line({0.0, 32.0}, {0.0, 0.0}), line({0.0, 0.0}, {14.0, 0.0}), line({14.0, 0.0}, {14.0, 8.0}),
         arc({30.0, -4.0}, {30.0, 16.0}, {14.0, 8.0}), line({30.0, 16.0}, {30.0, 24.0}),
         arc({0.0666765461403962, -27.999962951973515}, {30.0, 24.0}, {0.0, 32.0})},
        upright));
    const Shape dome = Must(RevolveFaces(half, Axis3{{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}, 360.0));
    Grooved out;
    std::vector<Shape> posts;
    for (int i = 0; i < 6; ++i) {
        const double turn = (degrees + 60.0 * i) * kPi / 180.0;
        posts.push_back(Cylinder(34.0 * std::cos(turn), 34.0 * std::sin(turn), -5.0, 9.0, 60.0));
    }
    out.body = Must(KernelAdapter::Boolean(dome, Must(UniteSolids(posts)), BooleanOp::Cut));
    for (const EdgeInfo& edge : KernelAdapter::EnumerateEdges(out.body)) {
        const auto isOn = [&](const Vec3& p) { return std::abs(std::hypot(p.x - x, p.y - y) - 9.0) < 0.02; };
        if (isOn(edge.start) && isOn(edge.end) && edge.length < 100.0) {
            out.edges.push_back(edge.index);
        }
    }
    return out;
}

TEST(SeamTest, RoundsAGrooveInTheSameWayWhereverItLies) {
    const Grooved beside = KnobWithGroove(60.0);
    const Grooved across = KnobWithGroove(0.0);
    ASSERT_NEAR(Volume(beside.body), Volume(across.body), 0.1);
    ASSERT_GT(across.edges.size(), beside.edges.size()) << "the line must divide an edge";
    // Such a body was right, but its volume was not.
    constexpr double kRadius = 2.0;
    const double wanted = Volume(beside.body) - Volume(Must(KernelAdapter::FilletEdges(beside.body, beside.edges, kRadius)));
    const Shape rounded = Must(KernelAdapter::FilletEdges(across.body, across.edges, kRadius));
    EXPECT_GT(wanted, 0.0);
    EXPECT_NEAR(Volume(across.body) - Volume(rounded), wanted, 0.04 * wanted);
    EXPECT_TRUE(KernelAdapter::Validate(rounded).isValid);
}

TEST(SeamTest, JoinsTheHalvesOfARodAgain) {
    const Shape rod = Cylinder(0.0, 0.0, 0.0, 10.0, 50.0);
    for (const bool alongX : {true, false}) {
        const auto half = [&](double from) {
            const Vec3 corner = alongX ? Vec3{-20.0, from, -5.0} : Vec3{from, -20.0, -5.0};
            return Must(KernelAdapter::MakeBox(alongX ? 40.0 : 20.0, alongX ? 20.0 : 40.0, 60.0, corner));
        };
        const Shape one = Must(KernelAdapter::Boolean(rod, half(0.0), BooleanOp::Common));
        const Shape other = Must(KernelAdapter::Boolean(rod, half(-20.0), BooleanOp::Common));
        TopologyHistory history;
        const auto whole = KernelAdapter::Boolean(one, other, BooleanOp::Fuse, &history);
        ASSERT_TRUE(whole) << whole.error;
        EXPECT_NEAR(Volume(whole.value), Volume(rod), 1.0e-6 * Volume(rod));
        EXPECT_EQ(history.faces.size(), KernelAdapter::EnumerateFaces(one).size());
    }
}

TEST(SeamTest, ASmoothLoftLeavesNoSlivers) {
    LoftSpec smooth;
    smooth.startWeight = 1.0;
    smooth.endWeight = 1.0;
    const Shape shoulder = Must(LoftSectionsWith({Disc(35.0, 110.0), Disc(14.0, 145.0)}, smooth));
    TopologyHistory history;
    const Shape lower = Cylinder(0.0, 0.0, 0.0, 35.0, 110.0);
    const Shape joined = Must(KernelAdapter::Boolean(lower, shoulder, BooleanOp::Fuse, &history));
    const Shape bottle = Must(KernelAdapter::Boolean(joined, Cylinder(0.0, 0.0, 145.0, 14.0, 20.0), BooleanOp::Fuse));
    const auto faces = KernelAdapter::EnumerateFaces(bottle);
    EXPECT_LE(faces.size(), 6U);
    EXPECT_EQ(history.faces.size(), 3U);
    const auto top = std::find_if(faces.begin(), faces.end(), [](const FaceInfo& face) { return std::abs(face.centroid.z - 165.0) < 1.0e-6; });
    ASSERT_NE(top, faces.end());
    const auto walls = KernelAdapter::HollowSolid(bottle, {top->index}, -2.0);
    ASSERT_TRUE(walls) << walls.error;
    EXPECT_NEAR(Volume(walls.value), 69408.0, 20.0);
}

TEST(SeamTest, WallsOfTwoThicknessesAreMeasured) {
    const Shape box = Must(KernelAdapter::MakeBox(60.0, 40.0, 30.0, {0.0, 0.0, 0.0}));
    HollowSpec spec;
    spec.inside = 2.0;
    spec.otherThickness = 5.0;
    for (const FaceInfo& face : KernelAdapter::EnumerateFaces(box)) {
        if (face.normal.z > 0.9) {
            spec.openFaces.push_back(face.index);
        } else if (face.normal.z < -0.9 || face.normal.x > 0.9) {
            spec.otherFaces.push_back(face.index);
        }
    }
    const auto walls = KernelAdapter::HollowSolid(box, spec);
    ASSERT_TRUE(walls) << walls.error;
    EXPECT_NEAR(Volume(walls.value), 60.0 * 40.0 * 30.0 - 53.0 * 36.0 * 25.0, 1.0);
    // Thicker than the body: the inside would turn inside out.
    spec.otherThickness = 29.0;
    spec.inside = 21.0;
    const auto none = KernelAdapter::HollowSolid(box, spec);
    EXPECT_FALSE(none) << Volume(none.value);
}

} // namespace
