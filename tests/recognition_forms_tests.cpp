// Find Features on shells, bent pipes, lofts and round cuts in curved bodies.
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/kernel/solid_options.hpp"
#include "spark3d/recognition/feature_recognition.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

using namespace spark3d;
using document::FeatureNode;
using document::FeatureType;
using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::SketchCurveKind;
namespace param = document::param;

namespace {

Shape Got(const kernel::Result<Shape>& made) {
    EXPECT_TRUE(made.ok) << made.error;
    return made.value;
}
Shape Cylinder(double radius, double height, kernel::Vec3 at = {}, kernel::Vec3 direction = {0, 0, 1}) {
    return Got(KernelAdapter::MakeCylinder(radius, height, {at, direction}));
}
Shape Join(const Shape& a, const Shape& b) {
    return Got(KernelAdapter::Boolean(a, b, BooleanOp::Fuse));
}
Shape Minus(const Shape& a, const Shape& b) {
    return Got(KernelAdapter::Boolean(a, b, BooleanOp::Cut));
}

int FaceOnTop(const Shape& body) {
    int top = -1;
    double highest = -1.0e9;
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (face.surfaceType == kernel::FaceSurfaceType::Plane && face.normal.z > 0.999 && face.centroid.z > highest) {
            top = face.index;
            highest = face.centroid.z;
        }
    }
    return top;
}
Shape Hollow(const Shape& body, double wall) {
    return Got(KernelAdapter::HollowSolid(body, {FaceOnTop(body)}, -wall));
}

/// A round bar that goes up, bends and goes on along X.
Shape BentBar(double radius) {
    const kernel::Plane3 upright{{0, 0, 0}, {0, -1, 0}, {1, 0, 0}};
    const std::vector<kernel::ProfileCurve> path{{SketchCurveKind::Line, {{0, 0}, {0, 20}}},
                                                 {SketchCurveKind::Arc, {{40, 20}, {40, 60}, {0, 20}}},
                                                 {SketchCurveKind::Line, {{40, 60}, {70, 60}}}};
    const Shape line = Got(kernel::MakePath(path, upright));
    return Got(kernel::SweepFaces(Got(KernelAdapter::MakeCircleFace(radius, {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}})), line, kernel::SweepOrientation::FollowPath));
}

/// Finds features that make the whole part.
recognition::Recognition Whole(const Shape& part) {
    const auto found = recognition::RecognizeFeatures(part);
    EXPECT_TRUE(found.ok) << found.error;
    if (!found) {
        return {};
    }
    EXPECT_TRUE(found.value.complete);
    EXPECT_LT(found.value.comparison.largestGap, 0.002);
    return found.value;
}

double ValueOf(const recognition::Recognition& found, FeatureType type, const char* name) {
    for (const auto& f : found.features) {
        if (f.type == type) {
            return f.parameters.contains(name) ? f.parameters.at(name) : 0.0;
        }
    }
    ADD_FAILURE() << "no such feature";
    return 0.0;
}

} // namespace

TEST(RecognizedForms, ABoxWithEvenWallsIsAShell) {
    const Shape box = Hollow(Got(KernelAdapter::MakeBox(80, 60, 30)), 2.0);
    const auto found = Whole(box);
    EXPECT_EQ(found.counts.shells, 1);
    EXPECT_EQ(found.counts.pockets, 0);
    EXPECT_DOUBLE_EQ(ValueOf(found, FeatureType::Shell, param::kThickness), -2.0);

    // A longer box keeps its walls.
    document::DocumentSession session;
    ASSERT_TRUE(session.AddFeatures(found.features).ok);
    FeatureNode base = *session.GetFeature(found.features[1].id);
    base.parameters[param::kDistance] = 40.0;
    ASSERT_TRUE(session.UpdateFeature(base).ok);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(session.GetBodyShape("body_1").value).value, 80.0 * 60 * 40 - 76.0 * 56 * 38, 1e-3);
}

TEST(RecognizedForms, PostsInsideComeAfterTheShell) {
    const Shape box = Join(Hollow(Got(KernelAdapter::MakeBox(80, 60, 30)), 2.0), Cylinder(4, 20, {20, 20, 2}));
    const auto found = Whole(box);
    EXPECT_EQ(found.counts.shells, 1);
    EXPECT_EQ(found.counts.extrusions, 2);
}

TEST(RecognizedForms, UnevenWallsAndTubesAreNoShells) {
    const Shape uneven = Minus(Got(KernelAdapter::MakeBox(80, 60, 30)), Got(KernelAdapter::MakeBox(76, 50, 28, {2, 5, 2})));
    EXPECT_EQ(Whole(uneven).counts.shells, 0);
    EXPECT_EQ(Whole(Minus(Cylinder(20, 50), Cylinder(18, 50))).counts.shells, 0);
}

TEST(RecognizedForms, ABentPipeIsASweepWithABore) {
    const Shape pipe = Minus(BentBar(10), BentBar(8));
    const auto found = Whole(pipe);
    EXPECT_EQ(found.counts.sweeps, 1);
    EXPECT_EQ(found.counts.pockets, 1);
}

TEST(RecognizedForms, FlangesOnABentPipeAreExtruded) {
    Shape part = Join(BentBar(10), Cylinder(25, 6));
    part = Join(part, Cylinder(25, 6, {64, 0, 60}, {1, 0, 0}));
    const auto found = Whole(Minus(part, BentBar(8)));
    EXPECT_EQ(found.counts.sweeps, 1);
    EXPECT_EQ(found.counts.extrusions, 2);
}

TEST(RecognizedForms, ASmoothShoulderIsALoft) {
    const auto disc = [](double radius, double z) { return Got(KernelAdapter::MakeCircleFace(radius, {{0, 0, z}, {0, 0, 1}, {1, 0, 0}})); };
    kernel::LoftSpec spec;
    spec.startWeight = 1.0;
    spec.endWeight = 1.5;
    const Shape shoulder = Got(kernel::LoftSectionsWith({disc(30, 50), disc(12, 80)}, spec));
    const Shape bottle = Join(Join(Cylinder(30, 50), shoulder), Cylinder(12, 15, {0, 0, 80}));
    const auto found = Whole(bottle);
    EXPECT_EQ(found.counts.lofts, 1);
    EXPECT_EQ(found.counts.extrusions, 2);
    EXPECT_NEAR(ValueOf(found, FeatureType::LoftSketch, param::kStartWeight), 1.0, 1e-3);
    EXPECT_NEAR(ValueOf(found, FeatureType::LoftSketch, param::kEndWeight), 1.5, 1e-3);
}

TEST(RecognizedForms, GripsInACurvedKnobAreOneCut) {
    // A round handle with a waist
    Shape knob = Minus(Cylinder(30, 40, {0, 0, -20}), Got(KernelAdapter::MakeTorus(45, 20, {{0, 0, 0}, {0, 0, 1}})));
    for (int i = 0; i < 5; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / 5.0;
        knob = Minus(knob, Cylinder(8, 80, {32 * std::cos(angle), 32 * std::sin(angle), -40}));
    }
    const auto found = Whole(knob);
    EXPECT_EQ(found.counts.revolutions, 1);
    EXPECT_EQ(found.counts.pockets, 1);
}
