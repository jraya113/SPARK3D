// The sizes that a part is made with, on its drawings.

#include "sketch_model_fixture.hpp"

#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/mbd/sketch_sizes.hpp"

#include <algorithm>
#include <memory>

namespace {

using namespace spark3d::document;
using spark3d::drawing::AddView;
using spark3d::drawing::DimensionKind;
using spark3d::drawing::FrameOf;
using spark3d::drawing::Measure;
using spark3d::drawing::ModelSizeOf;
using spark3d::drawing::StandardView;
using spark3d::drawing::View;
using spark3d::mbd::ModelDimensions;
using spark3d::mbd::OriginOfSize;
using spark3d::kernel::Vec2;
using spark3d::tests::Drawing;

class ModelSizesTest : public spark3d::tests::SketchModelTest {
protected:
    /// A plate of 40 x 20 with a hole, 12 high.
    void MakePlate() {
        auto data = Drawing().Rect({0, 0}, {40, 20}).Circle({15, 10}, 4.0).Data();
        const auto add = [&](SketchConstraintKind kind, std::vector<int> points, std::vector<int> curves, double value) {
            SketchConstraint c;
            c.id = data.nextId++;
            c.kind = kind;
            c.points = std::move(points);
            c.curves = std::move(curves);
            c.value = value;
            data.constraints.push_back(c);
        };
        add(SketchConstraintKind::HorizontalDistance, {data.points[0].id, data.points[1].id}, {}, 40.0);
        add(SketchConstraintKind::VerticalDistance, {data.points[1].id, data.points[2].id}, {}, 20.0);
        add(SketchConstraintKind::Diameter, {}, {data.curves.back().id}, 8.0);
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.name = "Outline";
        f.sketch = std::make_shared<const SketchData>(data);
        f.parameters = {{param::kPlane, static_cast<double>(StandardPlane::XY)}, {param::kOffset, 0.0}};
        sketch = Add(f);
        auto e = Extrude(sketch, ExtrudeExtent::Distance);
        e.parameters[param::kDistance] = 12.0;
        plate = Add(e);
    }
    [[nodiscard]] std::shared_ptr<spark3d::drawing::Model> Model() const {
        std::vector<spark3d::drawing::ModelBody> bodies;
        for (const auto& body : session.ListBodies()) {
            spark3d::drawing::ModelBody each{body.id, session.GetBodyShape(body.id).value, {}};
            bodies.push_back(std::move(each));
        }
        auto model = std::make_shared<spark3d::drawing::Model>(std::move(bodies));
        model->SetDimensions(ModelDimensions(session));
        return model;
    }
    int Look(StandardView from, Vec2 at) {
        View view;
        view.frame = FrameOf(from);
        view.at = at;
        return AddView(drawing, drawing.sheets[0], view);
    }
    [[nodiscard]] std::vector<double> Values(const spark3d::drawing::Model& model) const {
        std::vector<double> out;
        const auto& sheet = drawing.sheets[0];
        for (const auto& d : sheet.dimensions) {
            out.push_back(Measure(*model.Geometry(sheet, *spark3d::drawing::FindView(sheet, d.view)), d).value_or(-1.0));
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    std::string sketch;
    std::string plate;
    spark3d::drawing::Drawing drawing = spark3d::drawing::NewDrawing();
};

TEST_F(ModelSizesTest, ComeFromSketchesAndFeatures) {
    MakePlate();
    const auto sizes = ModelDimensions(session);
    ASSERT_EQ(sizes.size(), 4U);
    EXPECT_EQ(sizes[0].feature, "Outline");
    EXPECT_EQ(OriginOfSize(sizes[0].id).feature, sketch);
    EXPECT_GT(OriginOfSize(sizes[0].id).constraint, 0);
    EXPECT_EQ(OriginOfSize(sizes[3].id).feature, plate);
    EXPECT_EQ(OriginOfSize(sizes[3].id).constraint, 0);
    EXPECT_EQ(OriginOfSize(sizes[3].id).parameter, param::kDistance);
    // A sketch that shapes nothing does not belong on a drawing.
    ASSERT_TRUE(session.SetSuppressed(plate, true).ok);
    EXPECT_TRUE(ModelDimensions(session).empty());
}

TEST_F(ModelSizesTest, EachGoesToTheViewThatShowsIt) {
    MakePlate();
    const int top = Look(StandardView::Top, {150, 200});
    const int front = Look(StandardView::Front, {150, 80});
    const auto model = Model();
    auto& sheet = drawing.sheets[0];
    EXPECT_EQ(spark3d::drawing::RetrieveSizes(drawing, sheet, {top, front}, *model, {}, 1.0), 4);
    EXPECT_EQ(std::count_if(sheet.dimensions.begin(), sheet.dimensions.end(), [&](const auto& d) { return d.view == top; }), 3);
    EXPECT_EQ(Values(*model), (std::vector<double>{8.0, 12.0, 20.0, 40.0}));
    EXPECT_EQ(sheet.dimensions.back().kind, DimensionKind::Vertical) << "The height, seen from the front";
    for (const auto& d : sheet.dimensions) {
        const auto lines = model->Geometry(sheet, *spark3d::drawing::FindView(sheet, d.view));
        const bool isInside = d.textAt.u > lines->low.u && d.textAt.u < lines->high.u && d.textAt.v > lines->low.v && d.textAt.v < lines->high.v;
        EXPECT_TRUE(!isInside || d.kind == DimensionKind::Diameter) << "Text on the part";
    }
    EXPECT_EQ(spark3d::drawing::RetrieveSizes(drawing, sheet, {top, front}, *model, {}, 1.0), 0) << "They are there already";
    EXPECT_TRUE(spark3d::drawing::Compose(drawing, 0, *model, {}).lost.empty());
}

TEST_F(ModelSizesTest, FollowTheModelAndAreSaved) {
    MakePlate();
    const int front = Look(StandardView::Front, {150, 80});
    auto& sheet = drawing.sheets[0];
    ASSERT_EQ(spark3d::drawing::RetrieveSizes(drawing, sheet, {front}, *Model(), {plate + "/distance"}, 1.0), 1);
    auto changed = *session.GetFeature(plate);
    changed.parameters[param::kDistance] = 30.0;
    ASSERT_TRUE(session.UpdateFeature(changed).ok);
    EXPECT_EQ(Values(*Model()), std::vector<double>{30.0});

    const auto read = spark3d::drawing::Parse(spark3d::drawing::Serialize(drawing));
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.sheets[0].dimensions.size(), 1U);
    EXPECT_EQ(ModelSizeOf(read.value.sheets[0].dimensions[0]), plate + "/distance");

    // Through everything, it has no such size any more, and the drawing says so.
    changed.parameters[param::kExtent] = static_cast<double>(ExtrudeExtent::ThroughAll);
    ASSERT_TRUE(session.SetSuppressed(plate, true).ok);
    EXPECT_EQ(Values(*Model()), std::vector<double>{-1.0});
}

TEST_F(ModelSizesTest, LevelInTheSketchCanBeUprightInTheView) {
    MakePlate();
    View view;
    view.frame = FrameOf(StandardView::Top);
    std::swap(view.frame.right, view.frame.up);
    view.frame.right = {-view.frame.right.x, -view.frame.right.y, -view.frame.right.z}; // Turned by a quarter
    const int turned = AddView(drawing, drawing.sheets[0], view);
    const auto model = Model();
    ASSERT_EQ(spark3d::drawing::RetrieveSizes(drawing, drawing.sheets[0], {turned}, *model, {}, 1.0), 3);
    EXPECT_EQ(drawing.sheets[0].dimensions[0].kind, DimensionKind::Vertical);
    EXPECT_EQ(Values(*model), (std::vector<double>{8.0, 20.0, 40.0}));
}

TEST_F(ModelSizesTest, FilletsShowTheirRadius) {
    const auto body = Box(30, 20, 10);
    FeatureNode f;
    f.type = FeatureType::Fillet;
    f.targetBodyId = body;
    for (const auto& edge : session.ListEdges(body)) {
        if (std::abs(edge.info.midpoint.z - 5.0) < 1.0e-6 && edge.info.midpoint.x > 29.0 && edge.info.midpoint.y > 19.0) {
            f.targetEdgeIds = {edge.id};
        }
    }
    ASSERT_EQ(f.targetEdgeIds.size(), 1U);
    f.parameters = {{param::kRadius, 4.0}};
    const auto fillet = Add(f);
    const int top = Look(StandardView::Top, {150, 150});
    const auto model = Model();
    ASSERT_EQ(spark3d::drawing::RetrieveSizes(drawing, drawing.sheets[0], {top}, *model, {fillet + "/radius"}, 1.0), 1);
    const auto& size = drawing.sheets[0].dimensions[0];
    EXPECT_EQ(size.kind, DimensionKind::Radius);
    EXPECT_EQ(size.prefix, "R");
    EXPECT_EQ(Values(*model), std::vector<double>{4.0});
    const auto corner = model->Geometry(drawing.sheets[0], drawing.sheets[0].views[0])->high;
    EXPECT_GT(size.textAt.u, corner.u - 4.0);
    EXPECT_GT(size.textAt.v, corner.v - 4.0) << "Outside the corner that is round";
}

} // namespace
