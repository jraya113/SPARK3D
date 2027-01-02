// Find Features on hollow housings, threads and wheels with arms.
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mass_properties.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/recognition/feature_recognition.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

using namespace spark3d;
using document::DocumentSession;
using document::FeatureNode;
using document::FeatureType;
using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;
namespace param = document::param;

namespace {

Shape Got(const kernel::Result<Shape>& made) {
    EXPECT_TRUE(made.ok) << made.error;
    return made.value;
}
Shape Box(double x, double y, double z, kernel::Vec3 at = {}) {
    return Got(KernelAdapter::MakeBox(x, y, z, at));
}
Shape Cylinder(double radius, double height, kernel::Vec3 at) {
    return Got(KernelAdapter::MakeCylinder(radius, height, {at, {0, 0, 1}}));
}
Shape Join(const Shape& a, const Shape& b) {
    return Got(KernelAdapter::Boolean(a, b, BooleanOp::Fuse));
}
Shape Minus(const Shape& a, const Shape& b) {
    return Got(KernelAdapter::Boolean(a, b, BooleanOp::Cut));
}

const FeatureNode* First(const std::vector<FeatureNode>& features, FeatureType type) {
    const auto found = std::find_if(features.begin(), features.end(), [&](const auto& f) { return f.type == type; });
    return found == features.end() ? nullptr : &*found;
}

/// A document with the features of an imported part instead of the import.
struct Found {
    DocumentSession session;
    recognition::Recognition recognition;
    std::string import;

    explicit Found(const Shape& part, const std::vector<document::ParameterInput>& parameters = {}) {
        session.SetSketchSolver(sketch::SolveConstraints);
        EXPECT_TRUE(session.SetGlobalParameters(parameters).ok);
        FeatureNode f;
        f.type = FeatureType::ImportedBody;
        f.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(part).value);
        EXPECT_TRUE(session.AddFeature(f).ok);
        import = session.ListFeatures().back().id;
        const auto found = recognition::RecognizeImport(session, import);
        EXPECT_TRUE(found.ok) << found.error;
        recognition = found.value;
        EXPECT_TRUE(recognition.complete);
        EXPECT_TRUE(recognition.comparison.Matches());
        const auto used = recognition::UseFeatures(session, import, recognition);
        EXPECT_TRUE(used.ok) << used.error;
    }

    [[nodiscard]] double Volume() const { return session.GetBodyVolume("body_1").value; }
};

/// The space that a thread with slanted sides takes up around the z axis, or the ridge of one. `root` and `crest` are the
/// radii where the profile is wide and where it is narrow.
Shape Thread(double root, double crest, double from, double pitch, double turns) {
    const std::vector<kernel::Vec2> corners{{root, from}, {crest, from + 0.35 * pitch}, {crest, from + 0.45 * pitch}, {root, from + 0.8 * pitch}};
    std::vector<kernel::ProfileCurve> lines;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        lines.push_back({kernel::SketchCurveKind::Line, {corners[i], corners[(i + 1) % corners.size()]}});
    }
    const auto profile = Got(kernel::MakeProfileFaces(lines, {{}, {0, -1, 0}, {1, 0, 0}}));
    kernel::HelixSpec helix;
    helix.axis = {{}, {0, 0, 1}};
    helix.pitch = pitch;
    helix.turns = turns;
    helix.divided = true;
    return Got(kernel::SweepHelix(profile, helix));
}

/// A lid with a thread inside that runs out through its rim.
Shape Lid(double outer, double height) {
    const Shape cup = Minus(Cylinder(outer, height, {}), Cylinder(outer - 4, height, {0, 0, 2.5}));
    return Minus(cup, Thread(outer - 4.35, outer - 2.6, 4.0, 3.0, height / 3.0));
}

/// A disc with a hub and arms that bend.
Shape Wheel(int arms, double height) {
    Shape part = Join(Cylinder(35, 3, {}), Cylinder(10, 3 + height, {}));
    const Shape ring = Minus(Cylinder(30, height, {22, 0, 3}), Cylinder(27, height, {22, 0, 3}));
    const Shape arm = Got(KernelAdapter::Boolean(ring, Box(40, 40, height, {-7, 0, 3}), BooleanOp::Common));
    const Shape within = Got(KernelAdapter::Boolean(arm, Cylinder(32, height, {0, 0, 3}), BooleanOp::Common));
    for (int i = 0; i < arms; ++i) {
        part = Join(part, Got(kernel::RotateShape(within, {{}, {0, 0, 1}}, 360.0 * i / arms)));
    }
    return part;
}

} // namespace

TEST(RecognizedDetails, AHollowHousingKeepsItsWall) {
    // Walls of 2 mm, with a lip on the rim and a rib inside
    Shape part = Minus(Box(80, 50, 30), Box(76, 46, 30, {2, 2, 2}));
    part = Join(part, Minus(Box(78, 48, 2, {1, 1, 30}), Box(76, 46, 2, {2, 2, 30})));
    part = Join(part, Box(2, 46, 10, {39, 2, 2}));
    Found found(part);
    const auto* shell = First(found.recognition.features, FeatureType::Shell);
    ASSERT_NE(shell, nullptr);
    EXPECT_NEAR(std::abs(shell->parameters.at(param::kThickness)), 2.0, 1.0e-6);
}

TEST(RecognizedDetails, AThreadInsideComesBackAsACoil) {
    const Found lid(Lid(30, 16));
    EXPECT_EQ(lid.recognition.counts.coils, 1);
    const auto* coil = First(lid.recognition.features, FeatureType::Coil);
    ASSERT_NE(coil, nullptr);
    EXPECT_NEAR(coil->parameters.at(param::kPitch), 3.0, 1.0e-4);
    EXPECT_EQ(coil->booleanOp, BooleanOp::Cut);
}

TEST(RecognizedDetails, AThreadOnAShaftComesBackAsACoil) {
    const Found bolt(Minus(Cylinder(10, 40, {}), Thread(10.5, 8.5, 20.0, 2.5, 9.0)));
    EXPECT_EQ(bolt.recognition.counts.coils, 1);
}

TEST(RecognizedDetails, TheNumberOfArmsCanChange) {
    Found wheel(Wheel(5, 10));
    EXPECT_EQ(wheel.recognition.counts.patterns, 1);
    const auto* pattern = First(wheel.recognition.features, FeatureType::PatternCircular);
    ASSERT_NE(pattern, nullptr);
    EXPECT_EQ(pattern->parameters.at(param::kCount), 5.0);
    const auto changed = wheel.session.SetParameter(pattern->id, param::kCount, 4.0);
    ASSERT_TRUE(changed.ok) << changed.error;
    const auto compared = recognition::CompareSolids(Wheel(4, 10), wheel.session.GetBodyShape("body_1").value);
    ASSERT_TRUE(compared.ok) << compared.error;
    // The pattern may start at another arm, so the wheel can be turned.
    EXPECT_NEAR(compared.value.originalVolume, compared.value.rebuiltVolume, 0.1);
    EXPECT_NEAR(compared.value.originalArea, compared.value.rebuiltArea, 0.1);
}

TEST(RecognizedDetails, AThreadLiesOnItself) {
    const Shape lid = Lid(30, 16);
    const auto same = recognition::CompareSolids(lid, lid);
    ASSERT_TRUE(same.ok) << same.error;
    EXPECT_LT(same.value.largestGap, 1.0e-4);
}

TEST(HelicalCuts, TakeTheirWholeVolumeAway) {
    const Shape cup = Minus(Cylinder(30, 16, {}), Cylinder(26, 16, {0, 0, 2.5}));
    const double before = KernelAdapter::ComputeVolume(cup).value;
    for (const double from : {3.0, 3.7, 4.4}) {
        const Shape groove = Thread(25.65, 27.4, from, 3.0, 3.0);
        const double common = KernelAdapter::ComputeVolume(Got(KernelAdapter::Boolean(cup, groove, BooleanOp::Common))).value;
        const double after = KernelAdapter::ComputeVolume(Minus(cup, groove)).value;
        EXPECT_GT(common, 500.0);
        EXPECT_NEAR(before - after, common, 0.5) << from;
    }
}

TEST(HelicalCuts, AMovedThreadHasItsCenterWhereItShouldBe) {
    const Shape lid = Lid(30, 16);
    const auto here = kernel::VolumeProperties(kernel::OcctShape(lid)).CentreOfMass();
    const auto there = kernel::VolumeProperties(kernel::OcctShape(kernel::TranslateShape(lid, {100, 0, 0}).value)).CentreOfMass();
    EXPECT_NEAR(there.X() - here.X(), 100.0, 1.0e-2);
    EXPECT_NEAR(there.Y(), here.Y(), 1.0e-2);
}
