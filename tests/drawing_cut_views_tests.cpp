// Break-outs, slices and cropped views.

#include "spark3d/drawing/drawing.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/drawing/view_geometry.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace {

using namespace spark3d::drawing;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec2;

ModelBody Body(const std::string& id, const Shape& shape) {
    ModelBody body{id, shape, {}};
    for (std::size_t i = 0; i < KernelAdapter::EnumerateEdges(shape).size(); ++i) {
        body.edgeIds.push_back("edge" + std::to_string(i));
    }
    return body;
}

/// 60 wide, 40 deep and 20 high, with a hole of diameter 16 from above at (20, 12).
Shape Plate() {
    const auto drill = KernelAdapter::MakeCylinder(8.0, 40.0, {{20.0, 12.0, -10.0}, {0.0, 0.0, 1.0}});
    const auto plate = KernelAdapter::Boolean(KernelAdapter::MakeBox(60.0, 40.0, 20.0).value, drill.value, BooleanOp::Cut);
    EXPECT_TRUE(plate.ok) << plate.error;
    return plate.value;
}

int CountLines(const ViewGeometry& geometry, LineClass line) {
    return static_cast<int>(std::count_if(geometry.curves.begin(), geometry.curves.end(), [line](const DrawnCurve& c) { return c.line == line; }));
}

double HatchedArea(const ViewGeometry& geometry) {
    constexpr double kSpacing = 0.25;
    double length = 0.0;
    for (const auto& face : geometry.cuts) {
        for (const auto& [from, to] : Hatch(geometry, face, kSpacing)) {
            length += std::hypot(to.u - from.u, to.v - from.v);
        }
    }
    return length * kSpacing;
}

class DrawingCutViews : public ::testing::Test {
protected:
    DrawingCutViews() {
        View view;
        view.frame = FrameOf(StandardView::Front);
        view.at = {100.0, 150.0};
        front_ = AddView(drawing_, TheSheet(), view);
        view.frame = FrameOf(StandardView::Top);
        view.at = {100.0, 220.0};
        top_ = AddView(drawing_, TheSheet(), view);
    }

    Sheet& TheSheet() { return drawing_.sheets[0]; }
    View& Front() { return *FindView(TheSheet(), front_); }
    std::shared_ptr<const ViewGeometry> FrontLines() { return model_.Geometry(TheSheet(), Front()); }

    Drawing drawing_ = NewDrawing();
    Model model_{{Body("body", Plate())}};
    int front_ = 0;
    int top_ = 0;
};

TEST_F(DrawingCutViews, ABreakOutOpensAHole) {
    // Around the hole, and across the upper and the lower edge of the part.
    Front().breakOuts = {{{{5.0, -5.0}, {35.0, -5.0}, {35.0, 25.0}, {5.0, 25.0}}, false}};
    const auto lines = FrontLines();
    ASSERT_EQ(lines->error, "");
    ASSERT_EQ(lines->breakOutDepths.size(), 1U);
    EXPECT_NEAR(lines->breakOutDepths[0], 12.0, 1.0e-6) << "To the middle of the hole";
    EXPECT_NEAR(HatchedArea(*lines), (30.0 - 16.0) * 20.0, 4.0);
    EXPECT_EQ(CountLines(*lines, LineClass::Hidden), 0) << "The hole is open";
    EXPECT_EQ(CountLines(*lines, LineClass::BreakOut), 2) << "The outline is there only on the part";
    EXPECT_NEAR(lines->high.u - lines->low.u, 60.0, 1.0e-6);

    // The other view is as before.
    EXPECT_TRUE(model_.Geometry(TheSheet(), *FindView(TheSheet(), top_))->cuts.empty());
}

TEST_F(DrawingCutViews, ABreakOutHasADepth) {
    Front().breakOuts = {{{{5.0, -5.0}, {35.0, -5.0}, {35.0, 25.0}, {5.0, 25.0}}, false, 2.0}};
    auto lines = FrontLines();
    ASSERT_EQ(lines->error, "");
    EXPECT_NEAR(HatchedArea(*lines), 600.0, 6.0) << "In front of the hole";
    EXPECT_EQ(CountLines(*lines, LineClass::Hidden), 2);

    Front().breakOuts[0].depth = 100.0;
    lines = FrontLines();
    ASSERT_EQ(lines->error, "");
    EXPECT_TRUE(lines->cuts.empty()) << "Nothing is behind it";

    Front().breakOuts = {{{{40.0, 5.0}, {55.0, 5.0}, {55.0, 15.0}, {40.0, 15.0}}, false}};
    lines = FrontLines();
    EXPECT_NEAR(lines->breakOutDepths.at(0), 20.0, 1.0e-6) << "To the middle of the part, because there is no hole";
    EXPECT_NEAR(HatchedArea(*lines), 150.0, 2.0);
    EXPECT_EQ(CountLines(*lines, LineClass::BreakOut), 4);
}

TEST_F(DrawingCutViews, TwoBreakOutsMayOverlap) {
    Front().breakOuts = {{{{40.0, 5.0}, {50.0, 5.0}, {50.0, 15.0}, {40.0, 15.0}}, false, 5.0},
                         {{{45.0, 5.0}, {55.0, 5.0}, {55.0, 15.0}, {45.0, 15.0}}, false, 10.0}};
    const auto lines = FrontLines();
    ASSERT_EQ(lines->error, "");
    EXPECT_NEAR(HatchedArea(*lines), 50.0 + 100.0, 2.0);
}

TEST_F(DrawingCutViews, ASmoothBreakOutIsAThinCurve) {
    Front().breakOuts = {{{{42.0, 4.0}, {56.0, 5.0}, {54.0, 16.0}, {41.0, 15.0}}}};
    ASSERT_TRUE(IsUsable(Front().breakOuts[0]));
    const auto lines = FrontLines();
    ASSERT_EQ(lines->error, "");
    EXPECT_GT(CountLines(*lines, LineClass::BreakOut), 10);
    EXPECT_GT(HatchedArea(*lines), 150.0);
    EXPECT_FALSE(IsUsable({{{0.0, 0.0}, {10.0, 10.0}, {10.0, 0.0}, {0.0, 10.0}}, false})) << "It crosses itself";
    EXPECT_FALSE(IsUsable({{{0.0, 0.0}, {10.0, 10.0}}, false}));
}

TEST_F(DrawingCutViews, ACroppedViewShowsAPart) {
    Front().hiddenLines = true;
    Front().crop = Region{false, {25.0, 25.0}, {5.0, 10.0}};
    const auto lines = FrontLines();
    ASSERT_EQ(lines->error, "");
    EXPECT_NEAR(lines->low.u, 5.0, 1.0e-9);
    EXPECT_NEAR(lines->high.v, 25.0, 1.0e-9);
    for (const auto& drawn : lines->curves) {
        for (const auto& p : drawn.curve.points) {
            EXPECT_TRUE(Front().crop->Contains(p, 1.0e-6));
        }
    }
    EXPECT_EQ(CountLines(*lines, LineClass::Visible), 1) << "Only the upper edge";
    EXPECT_EQ(CountLines(*lines, LineClass::Hidden), 1) << "One side of the hole";

    // Together with a break-out, the hatching stops at the frame too.
    Front().breakOuts = {{{{1.0, 1.0}, {50.0, 1.0}, {50.0, 19.0}, {1.0, 19.0}}, false}};
    EXPECT_NEAR(HatchedArea(*FrontLines()), 7.0 * 9.0, 2.0);

    const auto graphics = Compose(drawing_, 0, model_, {});
    EXPECT_TRUE(graphics.errors.empty());
}

TEST_F(DrawingCutViews, SlicesShowOnlyTheCut) {
    // Upright through the hole, in the view from above. The front view would see it from its edge.
    View side;
    side.frame = FrameOf(StandardView::Right);
    side.at = {250.0, 150.0};
    const int id = AddView(drawing_, TheSheet(), side);
    FindView(TheSheet(), id)->slices = {{top_, {20.0, -5.0}, {20.0, 45.0}}};
    auto lines = model_.Geometry(TheSheet(), *FindView(TheSheet(), id));
    ASSERT_EQ(lines->error, "");
    EXPECT_NEAR(HatchedArea(*lines), (40.0 - 16.0) * 20.0, 6.0);
    EXPECT_EQ(CountLines(*lines, LineClass::Hidden), 0);
    EXPECT_EQ(CountLines(*lines, LineClass::Visible), 8) << "Two rectangles";

    FindView(TheSheet(), id)->slices = {{top_, {80.0, -5.0}, {80.0, 45.0}}};
    lines = model_.Geometry(TheSheet(), *FindView(TheSheet(), id));
    EXPECT_NE(lines->error, "") << "Beside the part";

    Remove(TheSheet(), top_);
    EXPECT_TRUE(FindView(TheSheet(), id)->slices.empty()) << "The view is whole again without its lines";
}

TEST_F(DrawingCutViews, AreSaved) {
    Front().crop = Region{false, {1.0, 2.0}, {30.0, 40.0}};
    Front().breakOuts = {{{{5.0, 1.0}, {35.0, 1.0}, {35.0, 15.0}}, false, 3.5}, {{{5.0, 1.0}, {35.0, 1.0}, {35.0, 15.0}}}};
    Front().slices = {{top_, {20.0, 0.0}, {25.0, 40.0}}};
    const auto text = Serialize(drawing_);
    const auto read = Parse(text);
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(Serialize(read.value), text);
    const View& view = *FindView(read.value.sheets[0], front_);
    ASSERT_TRUE(view.crop);
    EXPECT_EQ(view.crop->to.u, 30.0);
    ASSERT_EQ(view.breakOuts.size(), 2U);
    EXPECT_EQ(view.breakOuts[0].depth, 3.5);
    EXPECT_FALSE(view.breakOuts[1].depth);
    EXPECT_TRUE(view.breakOuts[1].smooth);
    ASSERT_EQ(view.slices.size(), 1U);
    EXPECT_EQ(view.slices[0].source, top_);
}

} // namespace
