// Sheet metal steps of SolidWorks files, rebuilt as features of a document.
#include "cadir_part.hpp"
#include "sketch_model_fixture.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/recognition/design_history.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace {

using namespace spark3d::tests;
using namespace spark3d::document;
using namespace spark3d;
using recognition::RebuildHistory;

/// The part in the file is an angle of sheet metal, 80 mm wide, with walls along the edge at z = 40.
class SheetMetalHistoryTest : public SketchModelTest {
protected:
    static constexpr double kThickness = 2.0;
    static constexpr double kRadius = 3.0;

    std::string EdgeNear(const std::string& body, Vec3 at) {
        std::string best;
        double nearest = 1.0e9;
        for (const auto& e : session.ListEdges(body)) {
            const auto& m = e.info.midpoint;
            if (const double d = std::hypot(m.x - at.x, m.y - at.y, m.z - at.z); d < nearest) {
                nearest = d;
                best = e.id;
            }
        }
        return best;
    }

    void MakeAngle() {
        FeatureNode f = From(FeatureType::SheetMetalContour, Sketch(Drawing().Chain({{0, 30}, {0, 0}, {60, 0}}, false)));
        f.parameters = {{param::kThickness, kThickness}, {param::kBendRadius, kRadius}, {param::kKFactor, 0.4}, {param::kWidth, 80}, {param::kSymmetric, 1}};
        sheetBody = BodyOf(Add(f));
    }
    void AddWall(Vec3 edge) {
        FeatureNode f;
        f.type = FeatureType::SheetMetalFlange;
        f.targetBodyId = sheetBody;
        f.targetEdgeIds = {EdgeNear(sheetBody, edge)};
        f.parameters = {{param::kLength, 20}, {param::kBendRadius, kRadius}, {param::kAngleDeg, 90}};
        Add(f);
    }
    [[nodiscard]] kernel::Shape Original() const { return session.GetBodyShape(sheetBody).value; }

    /// The steps up to the angle. SolidWorks lists the sketch first and does not say how wide the sheet is.
    static CadirPart AngleSteps() {
        CadirPart part;
        part.SheetStep("Flat-Pattern", "sldprt:flatten_bend");
        part.OtherList();
        const auto outline = part.Sketch(0);
        part.Line(outline, 0, 30, 0, 0);
        part.Line(outline, 0, 0, 60, 0);
        part.ListSketch(outline);
        part.SheetRule(kThickness, kRadius);
        part.SheetStep("Base-Flange", "sldprt:base_flange");
        return part;
    }
    /// SolidWorks draws each wall in a sketch of its own, but leaves out where it is.
    static void AddWallStep(CadirPart& part, double width) {
        part.SheetStep("Edge-Flange", "sldprt:edge_flange",
                       {{"sldprt:D7", {{"kind", "length"}, {"value", CadirPart::Literal(20)}}},
                        {"sldprt:D4", {{"kind", "angle"}, {"value", CadirPart::Literal(0.5 * kPi)}}}});
        const auto wall = part.Sketch(0);
        part.Rectangle(wall, 0, 0, width, 20 - kThickness);
        part.SheetStep("Fold", "sldprt:flatten_bend");
        part.ListSketch(wall);
        part.SheetStep("EdgeBend1", "sldprt:bend");
    }

    static void ExpectComplete(const kernel::Result<recognition::RebuiltHistory>& history, int steps) {
        ASSERT_TRUE(history) << history.error;
        EXPECT_TRUE(history.value.complete) << history.value.problemStep << ": " << history.value.problem;
        EXPECT_EQ(history.value.steps, steps);
    }
    static const FeatureNode* Find(const std::vector<FeatureNode>& features, FeatureType type) {
        const auto it = std::find_if(features.begin(), features.end(), [&](const auto& f) { return f.type == type; });
        return it == features.end() ? nullptr : &*it;
    }

    std::string sheetBody;
};

TEST_F(SheetMetalHistoryTest, WidthOfTheFirstSheetComesFromTheShape) {
    MakeAngle();
    const auto history = RebuildHistory(AngleSteps().Text(), Original());
    ExpectComplete(history, 2);
    const auto* sheet = Find(history.value.features, FeatureType::SheetMetalContour);
    ASSERT_NE(sheet, nullptr);
    EXPECT_EQ(sheet->name, "Base-Flange");
    EXPECT_NEAR(sheet->parameters.at(param::kWidth), 80, 1.0e-6);
    EXPECT_NEAR(sheet->parameters.at(param::kBendRadius), kRadius, 1.0e-6);
}

TEST_F(SheetMetalHistoryTest, WallsAreFoundByTheirBends) {
    MakeAngle();
    AddWall({32.5, 0, 40});
    auto part = AngleSteps();
    AddWallStep(part, 55); // Without the bend of the angle
    const auto history = RebuildHistory(part.Text(), Original());
    ExpectComplete(history, 3);
    const auto* wall = Find(history.value.features, FeatureType::SheetMetalFlange);
    ASSERT_NE(wall, nullptr);
    EXPECT_NEAR(wall->parameters.at(param::kLength), 20, 1.0e-6);

    // The steps can be changed.
    DocumentSession copy;
    ASSERT_TRUE(copy.LoadState(DocumentWithSteps(history.value.features)).ok);
    const double before = copy.GetBodyVolume(copy.ListBodies().front().id).value;
    ASSERT_TRUE(copy.SetParameter(wall->id, param::kLength, 30).ok);
    EXPECT_NEAR(copy.GetBodyVolume(copy.ListBodies().front().id).value, before + 10 * 55 * kThickness, 0.01);
}

TEST_F(SheetMetalHistoryTest, SheetGrowsToABendThatIsAwayFromItsEdge) {
    MakeAngle();
    const double top = session.GetBodyBoundingBox(sheetBody).value.min.y;
    FeatureNode strip = From(FeatureType::ExtrudeSketch, Sketch(Drawing().Rect(On(StandardPlane::XZ, {20, 0, 40}), On(StandardPlane::XZ, {60, 0, 50})), StandardPlane::XZ), sheetBody);
    strip.parameters = {{param::kExtent, static_cast<double>(ExtrudeExtent::Distance)}, {param::kDistance, kThickness}};
    const auto normal = session.GetFeature(strip.referenceFeatureId)->plane.normal.y;
    strip.parameters[param::kSide] = static_cast<double>((normal > 0.0) == (top > -0.5) ? ExtrudeSide::AlongNormal : ExtrudeSide::AgainstNormal);
    Add(strip);
    AddWall({40, 0, 50});
    auto part = AngleSteps();
    AddWallStep(part, 40);
    const auto history = RebuildHistory(part.Text(), Original());
    ExpectComplete(history, 3);
    const auto* grown = Find(history.value.features, FeatureType::ExtrudeSketch);
    ASSERT_NE(grown, nullptr);
    EXPECT_EQ(grown->name, "Sheet for Edge-Flange");
}

TEST_F(SheetMetalHistoryTest, NamesASheetMetalStepThatItCannotRebuild) {
    MakeAngle();
    auto part = AngleSteps();
    part.SheetStep("Corner1", "sldprt:corner");
    const auto history = RebuildHistory(part.Text(), Original());
    ASSERT_TRUE(history) << history.error;
    EXPECT_FALSE(history.value.complete);
    EXPECT_EQ(history.value.problemStep, "Corner1");
    EXPECT_EQ(history.value.rebuilt, 2);
}

} // namespace
