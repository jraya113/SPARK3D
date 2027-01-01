// Find Features on parts that once ran past its time limit, or came back with sizes that could not change.

#include "spark3d/document/document_session.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/recognition/feature_recognition.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

using namespace spark3d;
using document::DocumentSession;
using document::FeatureNode;
using document::FeatureType;
using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::ProfileCurve;
using kernel::Shape;
using kernel::SketchCurveKind;
using kernel::Vec2;

namespace {

constexpr kernel::Plane3 kGround{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};

Shape Join(const Shape& a, const Shape& b) {
    return KernelAdapter::Boolean(a, b, BooleanOp::Fuse).value;
}
Shape Minus(const Shape& a, const Shape& b) {
    return KernelAdapter::Boolean(a, b, BooleanOp::Cut).value;
}

Shape Faces(const std::vector<ProfileCurve>& curves, const kernel::Plane3& plane) {
    const auto made = kernel::MakeProfileFaces(curves, plane);
    EXPECT_TRUE(made.ok) << made.error;
    return made.value;
}

/// Turned around Z. The seams of its round faces lie at `angle`.
Shape Turned(const std::vector<ProfileCurve>& curves, double angle = 0.0) {
    const double x = std::cos(angle), y = std::sin(angle);
    const auto made = kernel::RevolveFaces(Faces(curves, {{0, 0, 0}, {y, -x, 0}, {x, y, 0}}), {{0, 0, 0}, {0, 0, 1}}, 360.0);
    EXPECT_TRUE(made.ok) << made.error;
    return made.value;
}

std::vector<ProfileCurve> Outline(const std::vector<Vec2>& corners) {
    std::vector<ProfileCurve> out;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        out.push_back({SketchCurveKind::Line, {corners[i], corners[(i + 1) % corners.size()]}});
    }
    return out;
}

/// A round bar that goes up 20 mm, around a quarter bend of 90 mm and 20 mm to the side.
Shape Elbow(double radius) {
    const Shape profile = Faces({{SketchCurveKind::Circle, {{0, 0}}, radius}}, {{0, 0, 20}, {0, 0, 1}, {1, 0, 0}});
    const auto bend = kernel::RevolveFaces(profile, {{90, 0, 20}, {0, 1, 0}}, 90.0);
    EXPECT_TRUE(bend.ok) << bend.error;
    return Join(Join(KernelAdapter::MakeCylinder(radius, 20, {{0, 0, 0}, {0, 0, 1}}).value, bend.value),
                KernelAdapter::MakeCylinder(radius, 20, {{90, 0, 110}, {1, 0, 0}}).value);
}

/// The outline of a wheel whose rim is made of arcs that go over smoothly into each other. Their centers are at
/// no round places.
std::vector<ProfileCurve> WavyRim(int waves, double radius) {
    const double step = std::numbers::pi / waves;
    const double reach = radius * std::sin(0.5 * step);
    const auto at = [&](double k, double r) { return Vec2{r * std::cos(0.1 + k * step), r * std::sin(0.1 + k * step)}; };
    const double middle = std::sqrt(radius * radius - reach * reach);
    std::vector<ProfileCurve> out;
    for (int k = 0; k < 2 * waves; ++k) {
        const Vec2 before = at(k - 0.5, middle);
        const Vec2 after = at(k + 0.5, middle);
        const bool outward = k % 2 == 0;
        out.push_back({SketchCurveKind::Arc, {at(k, radius), outward ? before : after, outward ? after : before}});
    }
    return out;
}

const FeatureNode* First(const recognition::Recognition& found, FeatureType type) {
    for (const auto& f : found.features) {
        if (f.type == type) {
            return &f;
        }
    }
    return nullptr;
}

} // namespace

TEST(RecognitionLimits, ABoreAroundABendLeavesTimeForTheRest) {
    // The straight end of the bore looks like a hole. Closing it gives the same part again.
    Shape elbow = Join(Elbow(30.0), KernelAdapter::MakeCylinder(55, 12, {{0, 0, 0}, {0, 0, 1}}).value);
    elbow = Minus(elbow, Elbow(25.0));
    for (int i = 0; i < 4; ++i) {
        const double turn = (i + 0.5) * std::numbers::pi / 2.0;
        const kernel::Vec3 at{42.5 * std::cos(turn), 42.5 * std::sin(turn), 0};
        elbow = Minus(elbow, KernelAdapter::MakeCylinder(5.5, 12, {at, {0, 0, 1}}).value);
    }
    elbow = Minus(elbow, KernelAdapter::MakeBox(10, 6, 4, {37, -3, 0}).value);
    recognition::RecognitionOptions options;
    options.secondsAtMost = 20.0;
    const auto found = recognition::RecognizeFeatures(elbow, options);
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_EQ(found.value.counts.holes, 1);
    EXPECT_EQ(found.value.counts.patterns, 1) << "of four holes";
    EXPECT_EQ(found.value.counts.pockets, 2) << "the keyway and the bore";
    EXPECT_EQ(found.value.counts.sweeps, 1);
    EXPECT_TRUE(found.value.complete);
    EXPECT_TRUE(found.value.comparison.Matches());
}

TEST(RecognitionLimits, AWheelOfArcsIsOneExtrusionWithItsBore) {
    // The hollows between the waves look like fillets. Taking them off fails, and takes long.
    Shape wheel = KernelAdapter::Extrude(Faces(WavyRim(16, 40.0), kGround), {0, 0, 1}, 12.0).value;
    wheel = Minus(wheel, KernelAdapter::MakeCylinder(6, 12, {{0, 0, 0}, {0, 0, 1}}).value);
    const auto found = recognition::RecognizeFeatures(wheel);
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_TRUE(found.value.complete);
    EXPECT_EQ(found.value.counts.extrusions, 1);
    EXPECT_EQ(found.value.counts.holes, 1);
    EXPECT_TRUE(found.value.comparison.Matches()) << found.value.comparison.largestGap;
}

TEST(RecognitionLimits, AnArcThatWasTurnedComesBackAsAnArc) {
    // The round part under the head of a knob, with a tube that is wider than the ring it runs around. A section
    // of that is a spline.
    std::vector<ProfileCurve> outline = Outline({{0, 0}, {14, 0}, {14, 8}, {30, 16}, {30, 32}, {0, 32}});
    outline[2] = {SketchCurveKind::Arc, {{14, 28}, {14, 8}, {30, 16}}};
    const auto found = recognition::RecognizeFeatures(Turned(outline));
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_TRUE(found.value.comparison.Matches());
    const auto* sketch = First(found.value, FeatureType::Sketch);
    ASSERT_NE(sketch, nullptr);
    int arcs = 0;
    for (const auto& c : sketch->sketch->curves) {
        EXPECT_NE(c.kind, SketchCurveKind::Spline);
        arcs += c.kind == SketchCurveKind::Arc ? 1 : 0;
    }
    EXPECT_EQ(arcs, 1);
}

TEST(RecognitionLimits, BothEndsOfAShaftWithAKeywayAreOneChamfer) {
    // The seams of cone and cylinder differ at one end, so the circle between them is in two pieces. There the
    // inertia is not calculated as closely.
    Shape shaft = Turned(Outline({{0, 0}, {13.5, 0}, {15, 1.5}, {15, 50}, {20, 50}, {20, 110}, {12.5, 110}, {12.5, 143.5}, {0, 143.5}}));
    shaft = Join(shaft, Turned(Outline({{0, 143.5}, {12.5, 143.5}, {11, 145}, {0, 145}}), 0.42));
    const Shape key = Join(KernelAdapter::MakeBox(4, 8, 24, {11, -4, 13}).value,
                           Join(KernelAdapter::MakeCylinder(4, 4, {{11, 0, 13}, {1, 0, 0}}).value,
                                KernelAdapter::MakeCylinder(4, 4, {{11, 0, 37}, {1, 0, 0}}).value));
    const auto found = recognition::RecognizeFeatures(Minus(shaft, key));
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_TRUE(found.value.complete);
    EXPECT_EQ(found.value.counts.chamfers, 1);
    const auto* chamfer = First(found.value, FeatureType::Chamfer);
    ASSERT_NE(chamfer, nullptr);
    EXPECT_EQ(chamfer->targetEdgeIds.size(), 2u);
}

TEST(RecognitionLimits, EverySizeOfAShaftWithABevelCanChange) {
    // The collar is so narrow that its bevel counts as a face of its own, and stays in the outline.
    const Shape shaft = Turned(Outline({{0, 0}, {13.5, 0}, {15, 1.5}, {15, 3.5}, {12.5, 3.5}, {12.5, 50}, {20, 50}, {20, 85}, {0, 85}}));
    const auto found = recognition::RecognizeFeatures(shaft);
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_TRUE(found.value.complete);
    EXPECT_TRUE(found.value.comparison.Matches());
    int sizes = 0;
    for (const auto& f : found.value.features) {
        for (std::size_t i = 0; f.sketch && i < f.sketch->constraints.size(); ++i) {
            const auto& c = f.sketch->constraints[i];
            if (c.value == 0.0) {
                continue;
            }
            DocumentSession session;
            session.SetSketchSolver(sketch::SolveConstraints);
            ASSERT_TRUE(session.AddFeatures(found.value.features).ok);
            sketch::SketchEditor editor(*f.sketch);
            EXPECT_EQ(editor.SetDimension(c.id, 1.05 * c.value), "") << "size " << c.value;
            const auto set = session.SetSketch(f.id, editor.Data());
            EXPECT_TRUE(set.ok) << "size " << c.value << ": " << set.error;
            ++sizes;
        }
    }
    EXPECT_GE(sizes, 6);
}
