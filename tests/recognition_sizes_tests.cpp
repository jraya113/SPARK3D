// Find Features on slanted walls and equal shapes, and the sizes that it ties together.
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"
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

/// A block whose four sides lean inwards on the way up by this many degrees.
Shape Slanted(double x, double y, double z, double taper, kernel::Vec3 at = {}) {
    const auto rectangle = Got(kernel::MakeProfileFaces(
        {{kernel::SketchCurveKind::Line, {{-x / 2, -y / 2}, {x / 2, -y / 2}}},
         {kernel::SketchCurveKind::Line, {{x / 2, -y / 2}, {x / 2, y / 2}}},
         {kernel::SketchCurveKind::Line, {{x / 2, y / 2}, {-x / 2, y / 2}}},
         {kernel::SketchCurveKind::Line, {{-x / 2, y / 2}, {-x / 2, -y / 2}}}},
        {at, {0, 0, 1}, {1, 0, 0}}));
    return Got(kernel::ExtrudeTapered(rectangle, {0, 0, z}, taper));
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

/// A plate with four posts at the corners, and a blind hole in each.
Shape PlateWithPosts(double acrossX) {
    Shape part = Box(100, 60, 5, {-50, -30, 0});
    for (const double x : {-acrossX / 2, acrossX / 2}) {
        for (const double y : {-20.0, 20.0}) {
            part = Join(part, Cylinder(5, 15, {x, y, 5}));
        }
    }
    for (const double x : {-acrossX / 2, acrossX / 2}) {
        for (const double y : {-20.0, 20.0}) {
            part = Minus(part, Cylinder(2, 10, {x, y, 10}));
        }
    }
    return part;
}

} // namespace

TEST(RecognizedSizes, SlantedWallsGetOneAngle) {
    const Found block(Slanted(80, 50, 30, 4.0));
    const auto* extrusion = First(block.recognition.features, FeatureType::ExtrudeSketch);
    ASSERT_NE(extrusion, nullptr);
    EXPECT_NEAR(std::abs(extrusion->parameters.at(param::kTaperDeg)), 4.0, 1.0e-6);
    EXPECT_EQ(block.recognition.counts.lofts, 0);
}

TEST(RecognizedSizes, APocketMayHaveSlantedWalls) {
    const Found block(Minus(Box(100, 70, 30, {-50, -35, 0}), Slanted(60, 40, 20, -5.0, {0, 0, 10})));
    EXPECT_EQ(block.recognition.counts.pockets, 1);
    const auto& features = block.recognition.features;
    EXPECT_TRUE(std::any_of(features.begin(), features.end(), [](const auto& f) {
        const auto taper = f.parameters.find(param::kTaperDeg);
        return f.booleanOp == BooleanOp::Cut && taper != f.parameters.end() && std::abs(std::abs(taper->second) - 5.0) < 1.0e-6;
    }));
}

TEST(RecognizedSizes, PostsAndTheirHolesMoveTogether) {
    Found part(PlateWithPosts(70));
    EXPECT_EQ(part.recognition.counts.patterns, 2);
    ASSERT_EQ(part.recognition.parameters.size(), 2U);
    EXPECT_EQ(part.session.GetGlobalParameterValue("spacing_x"), 70.0);
    EXPECT_EQ(part.session.GetGlobalParameterValue("spacing_y"), 40.0);

    const auto moved = part.session.SetGlobalParameter("spacing_x", "50");
    ASSERT_TRUE(moved.ok) << moved.error;
    const auto compared = recognition::CompareSolids(PlateWithPosts(50), part.session.GetBodyShape("body_1").value);
    ASSERT_TRUE(compared.ok) << compared.error;
    EXPECT_TRUE(compared.value.Matches());

    ASSERT_TRUE(part.session.Undo().ok);
    ASSERT_TRUE(part.session.Undo().ok);
    EXPECT_EQ(recognition::ImportOf(part.session, "body_1"), part.import) << "one step brings the import back";
    EXPECT_TRUE(part.session.ListGlobalParameters().empty());
}

TEST(RecognizedSizes, KeepsTheParametersThatAreThere) {
    const Found part(PlateWithPosts(70), {{"Spacing_X", "12"}});
    EXPECT_EQ(part.session.GetGlobalParameterValue("Spacing_X"), 12.0);
    EXPECT_EQ(part.session.GetGlobalParameterValue("spacing_x_2"), 70.0);
}

TEST(RecognizedSizes, TheNumberOfHolesInACircleCanChange) {
    const auto ring = [](int holes) {
        Shape part = Minus(Cylinder(50, 10, {}), Cylinder(15, 10, {}));
        for (int i = 0; i < holes; ++i) {
            const double turn = 2.0 * std::numbers::pi * i / holes;
            part = Minus(part, Cylinder(4, 10, {35 * std::cos(turn), 35 * std::sin(turn), 0}));
        }
        return part;
    };
    Found part(ring(6));
    const auto* pattern = First(part.recognition.features, FeatureType::PatternCircular);
    ASSERT_NE(pattern, nullptr);
    ASSERT_TRUE(part.session.SetParameter(pattern->id, param::kCount, 8).ok);
    EXPECT_NEAR(part.Volume(), KernelAdapter::ComputeVolume(ring(8)).value, 1.0e-2);
}

TEST(RecognizedSizes, CoolingFinsShareOneHeight) {
    const auto sink = [](double height) {
        Shape part = Box(60, 40, 5, {-30, -20, 0});
        for (int i = 0; i < 6; ++i) {
            part = Join(part, Box(2, 40, height, {-30.0 + i * 11.6, -20, 5}));
        }
        return part;
    };
    Found part(sink(20));
    const auto features = part.session.ListFeatures();
    const auto* outline = First(features, FeatureType::Sketch);
    ASSERT_NE(outline, nullptr);
    sketch::SketchEditor editor(*outline->sketch);
    for (const auto& c : outline->sketch->constraints) {
        if (std::abs(c.value - 20.0) < 1.0e-9) {
            EXPECT_EQ(editor.SetDimension(c.id, 30.0), "");
        }
    }
    const auto higher = part.session.SetSketch(outline->id, editor.Data());
    ASSERT_TRUE(higher.ok) << higher.error;
    // The outline may hang from the tops of the fins, so that the base gives way. The fins keep their shape.
    const auto dimensions = std::count_if(outline->sketch->constraints.begin(), outline->sketch->constraints.end(),
                                          [](const auto& c) { return document::IsDimension(c.kind); });
    EXPECT_LT(dimensions, 9);
}

TEST(RecognizedSizes, AKnobStaysOnItsAxisAndItsFoot) {
    // The arc on top has its center beside the axis, and the one below ends level under the rim.
    using Kind = kernel::SketchCurveKind;
    const auto half = Got(kernel::MakeProfileFaces(
        {{Kind::Line, {{0.0, 32.0}, {0.0, 0.0}}},
         {Kind::Line, {{0.0, 0.0}, {14.0, 0.0}}},
         {Kind::Line, {{14.0, 0.0}, {14.0, 8.0}}},
         {Kind::Arc, {{30.0, -4.0}, {30.0, 16.0}, {14.0, 8.0}}},
         {Kind::Line, {{30.0, 16.0}, {30.0, 24.0}}},
         {Kind::Arc, {{0.0666765461403962, -27.999962951973515}, {30.0, 24.0}, {0.0, 32.0}}}},
        {{0, 0, 0}, {0, -1, 0}, {1, 0, 0}}));
    Found knob(Got(kernel::RevolveFaces(half, {{0, 0, 0}, {0, 0, 1}}, 360.0)));
    const auto features = knob.session.ListFeatures();
    const auto* sketch = First(features, FeatureType::Sketch);
    ASSERT_NE(sketch, nullptr);
    const std::string body = knob.session.ListBodies().front().id;
    int sizes = 0;
    for (const auto& size : sketch->sketch->constraints) {
        if (!document::IsDimension(size.kind) || size.driven) {
            continue;
        }
        ++sizes;
        for (const double by : {0.95, 1.05}) {
            sketch::SketchEditor editor(*sketch->sketch);
            EXPECT_EQ(editor.SetDimension(size.id, size.value * by), "") << size.value << " times " << by;
            const auto changed = knob.session.SetSketch(sketch->id, editor.Data());
            ASSERT_TRUE(changed.ok) << changed.error;
            const auto bounds = KernelAdapter::ComputeBoundingBox(Got(knob.session.GetBodyShape(body))).value;
            EXPECT_NEAR(bounds.min.z, 0.0, 1.0e-3) << size.value << " times " << by;
            EXPECT_NEAR(bounds.min.x, -bounds.max.x, 1.0e-3) << size.value << " times " << by;
        }
    }
    EXPECT_EQ(sizes, 8); // Two diameters and six lengths
}

TEST(RecognizedSizes, SaysThatAnEdgeIsGoneWithoutItsId) {
    DocumentSession session;
    FeatureNode box;
    box.type = FeatureType::Box;
    box.parameters = {{"dx", 20}, {"dy", 20}, {"dz", 20}};
    ASSERT_TRUE(session.AddFeature(box).ok);
    FeatureNode fillet;
    fillet.type = FeatureType::Fillet;
    fillet.targetBodyId = "body_1";
    fillet.targetEdgeIds = {"body_1/edge/99"};
    fillet.parameters = {{param::kRadius, 2.0}};
    const auto added = session.AddFeature(fillet);
    EXPECT_FALSE(added.ok);
    EXPECT_NE(added.error.find("is gone"), std::string::npos) << added.error;
    EXPECT_EQ(added.error.find("/edge/"), std::string::npos) << added.error;
}
