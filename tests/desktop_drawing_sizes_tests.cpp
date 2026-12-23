// Sizes of the model on the sheet, and changing the part there.

#include "desktop_drawing_fixture.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "value_box.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace {

using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::document::SketchConstraint;
using spark3d::document::SketchConstraintKind;
using spark3d::document::SketchData;
using spark3d::drawing::FindDimension;

class DrawingSizesTest : public DesktopDrawingTest {
protected:
    DrawingSizesTest() { Canvas().resize(1200, 850); }

    std::vector<double> Values() {
        std::vector<double> out;
        for (const auto& each : TheSheet().dimensions) {
            const auto geometry = Canvas().CurrentModel().Geometry(TheSheet(), *FindView(TheSheet(), each.view));
            out.push_back(spark3d::drawing::Measure(*geometry, each).value_or(-1.0));
        }
        std::sort(out.begin(), out.end());
        return out;
    }
    int DimensionOf(double value) {
        for (const auto& each : TheSheet().dimensions) {
            const auto geometry = Canvas().CurrentModel().Geometry(TheSheet(), *FindView(TheSheet(), each.view));
            if (std::abs(spark3d::drawing::Measure(*geometry, each).value_or(-1.0) - value) < 1.0e-6) {
                return each.id;
            }
        }
        ADD_FAILURE() << "no dimension of " << value;
        return 0;
    }
};

TEST_F(DrawingSizesTest, ComeOntoTheSheetAndChangeThePart) {
    AddFourViews();
    ClickAndAccept(QStringLiteral("retrieveDimensionsButton"));
    ASSERT_EQ(Values(), (std::vector<double>{20.0, 40.0, 60.0})) << refusal << "Each once, though several views could show it";
    const int width = DimensionOf(60.0);

    Edit(width, {{"inPart", 75.0}});
    EXPECT_EQ(Values(), (std::vector<double>{20.0, 40.0, 75.0})) << status;
    const auto box = session.ListFeatures().front();
    EXPECT_DOUBLE_EQ(box.parameters.at("dx"), 75.0) << "The part itself";
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_DOUBLE_EQ(session.ListFeatures().front().parameters.at("dx"), 60.0);

    Click(QStringLiteral("retrieveDimensionsButton"));
    EXPECT_EQ(TheSheet().dimensions.size(), 3U) << "They are all there";
    EXPECT_NE(status.find("has all sizes"), std::string::npos) << status;
}

TEST_F(DrawingSizesTest, ATextAloneLeavesThePartAsItIs) {
    AddFourViews();
    ClickAndAccept(QStringLiteral("retrieveDimensionsButton"));
    const auto before = session.ContentId();
    Edit(DimensionOf(60.0), {{"meaning", 2}});
    EXPECT_TRUE(FindDimension(TheSheet(), DimensionOf(60.0))->reference);
    EXPECT_EQ(session.ContentId(), before);
}

TEST_F(DrawingSizesTest, FormulasStayAndCanBeTyped) {
    ASSERT_TRUE(session.SetGlobalParameter("width", "30").ok);
    AddFourViews();
    ClickAndAccept(QStringLiteral("retrieveDimensionsButton"));
    WithPanel([&]() { emit Canvas().EditRequested(DimensionOf(60.0)); },
              [&](QDialog& panel) {
                  auto* value = panel.findChild<spark3d::ui::desktop::ValueBox*>(QStringLiteral("inPart"));
                  ASSERT_NE(value, nullptr);
                  value->SetFormula(QStringLiteral("width * 3"));
                  Accept(panel);
              });
    const auto box = session.ListFeatures().front();
    EXPECT_DOUBLE_EQ(box.parameters.at("dx"), 90.0) << refusal;
    EXPECT_EQ(box.formulas.at("dx"), "width * 3");
}

TEST_F(DrawingSizesTest, AChangedSketchIsSolvedAgain) {
    SketchData data;
    data.nextId = 1;
    const auto point = [&](double u, double v) {
        data.points.push_back({data.nextId++, {u, v}});
        return data.points.back().id;
    };
    const int a = point(0, 0);
    const int b = point(30, 0);
    const int c = point(30, 10);
    const int d = point(0, 10);
    const auto line = [&](int from, int to) {
        spark3d::document::SketchCurve curve;
        curve.id = data.nextId++;
        curve.kind = spark3d::kernel::SketchCurveKind::Line;
        curve.points = {from, to};
        data.curves.push_back(curve);
        return curve.id;
    };
    const int bottom = line(a, b);
    const int right = line(b, c);
    const int top = line(c, d);
    const int left = line(d, a);
    const auto rule = [&](SketchConstraintKind kind, std::vector<int> points, std::vector<int> curves, double value) {
        SketchConstraint constraint;
        constraint.id = data.nextId++;
        constraint.kind = kind;
        constraint.points = std::move(points);
        constraint.curves = std::move(curves);
        constraint.value = value;
        data.constraints.push_back(constraint);
    };
    rule(SketchConstraintKind::Fixed, {a}, {}, 0.0);
    rule(SketchConstraintKind::Horizontal, {}, {bottom}, 0.0);
    rule(SketchConstraintKind::Horizontal, {}, {top}, 0.0);
    rule(SketchConstraintKind::Vertical, {}, {right}, 0.0);
    rule(SketchConstraintKind::Vertical, {}, {left}, 0.0);
    rule(SketchConstraintKind::HorizontalDistance, {a, b}, {}, 30.0);
    rule(SketchConstraintKind::VerticalDistance, {b, c}, {}, 10.0);
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.name = "Outline";
    sketch.sketch = std::make_shared<const SketchData>(data);
    sketch.parameters = {{spark3d::document::param::kPlane, static_cast<double>(spark3d::document::StandardPlane::XY)}, {spark3d::document::param::kOffset, 40.0}};
    const auto drawn = session.AddFeature(sketch);
    ASSERT_TRUE(drawn.ok) << drawn.error;
    FeatureNode block;
    block.type = FeatureType::ExtrudeSketch;
    block.referenceFeatureId = drawn.affectedFeatureIds.front();
    block.parameters = {{spark3d::document::param::kDistance, 5.0}};
    const auto made = session.AddFeature(block);
    ASSERT_TRUE(made.ok) << made.error;
    workspace.RefreshFromDocument();

    AddTopView();
    ClickAndUse(QStringLiteral("retrieveDimensionsButton"), [&](QDialog& panel) {
        panel.findChild<QCheckBox*>(QStringLiteral("features"))->setChecked(false);
        Accept(panel);
    });
    ASSERT_EQ(Values(), (std::vector<double>{10.0, 30.0})) << refusal;
    Edit(DimensionOf(30.0), {{"inPart", 45.0}});
    EXPECT_EQ(Values(), (std::vector<double>{10.0, 45.0})) << refusal;
    const auto now = session.GetFeature(sketch.id.empty() ? drawn.affectedFeatureIds.front() : sketch.id);
    EXPECT_NEAR(now->sketch->points[1].at.u - now->sketch->points[0].at.u, 45.0, 1.0e-6);
}

} // namespace
