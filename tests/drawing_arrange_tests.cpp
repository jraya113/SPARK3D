// Several dimensions at once, center lines by hand, flat patterns, shading and what the user draws on a sheet
#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/template.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

using namespace spark3d::drawing;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;

constexpr double kPi = std::numbers::pi;

ModelBody Body(const std::string& id, const Shape& shape) {
    ModelBody body{id, shape, {}};
    for (std::size_t i = 0; i < KernelAdapter::EnumerateEdges(shape).size(); ++i) {
        body.edgeIds.push_back("edge" + std::to_string(i));
    }
    return body;
}

Shape Drilled(Shape plate, double u, double v, double radius) {
    const auto drill = KernelAdapter::MakeCylinder(radius, 40.0, {{u, v, -10.0}, {0.0, 0.0, 1.0}});
    const auto cut = KernelAdapter::Boolean(plate, drill.value, BooleanOp::Cut);
    EXPECT_TRUE(cut.ok) << cut.error;
    return cut.value;
}

/// 80 wide and 50 deep, seen from above, with four holes of diameter 6 and one of diameter 20.
class SheetTest : public ::testing::Test {
protected:
    SheetTest() {
        Shape plate = KernelAdapter::MakeBox(80.0, 50.0, 10.0).value;
        for (const auto& [u, v] : {std::pair{10.0, 10.0}, std::pair{70.0, 10.0}, std::pair{70.0, 40.0}, std::pair{10.0, 40.0}}) {
            plate = Drilled(plate, u, v, 3.0);
        }
        plate = Drilled(plate, 40.0, 25.0, 10.0);
        model = std::make_unique<Model>(std::vector<ModelBody>{Body("plate", plate)});
        View top;
        top.frame = FrameOf(StandardView::Top);
        top.at = {100.0, 100.0};
        view = AddView(drawing, sheet(), top);
    }

    Sheet& sheet() { return drawing.sheets[0]; }
    View& top() { return *FindView(sheet(), view); }
    const ViewGeometry& geometry() { return *model->Geometry(sheet(), top()); }
    Anchor Pick(double u, double v) {
        const auto anchor = PickAnchor(geometry(), {u, v}, 1.0, false);
        EXPECT_TRUE(anchor) << u << ", " << v;
        return anchor.value_or(Anchor{});
    }
    SheetGraphics Show() { return Compose(drawing, 0, *model, info); }
    static std::vector<std::string> TextsOf(const SheetGraphics& graphics, int owner) {
        std::vector<std::string> out;
        for (const auto& label : graphics.labels) {
            if (label.owner == owner) {
                out.push_back(label.text);
            }
        }
        return out;
    }

    Drawing drawing = NewDrawing();
    std::unique_ptr<Model> model;
    DocumentInfo info{"Plate", "Steel", "2026-01-01"};
    int view = 0;
};

using DrawingSets = SheetTest;

TEST_F(DrawingSets, AnEdgeCanBePickedNearItsEnd) {
    // The lower edge goes from 0, 0 to 80, 0.
    const auto isWhole = [&](double u, double v, double reach, PickFirst first = PickFirst::Nearest) {
        const auto anchor = PickAnchor(geometry(), {u, v}, reach, false, first);
        return anchor && anchor->kind == AnchorKind::Whole;
    };
    EXPECT_FALSE(isWhole(1.0, 0.1, 5.0)) << "close to the corner, the corner is meant";
    EXPECT_TRUE(isWhole(4.0, 0.1, 5.0));
    EXPECT_FALSE(isWhole(4.0, 0.1, 5.0, PickFirst::Points)) << "what is drawn still snaps to the corner";
    // The edge at the left is 50 long. However far a click reaches, its corners
    // leave the middle of it.
    EXPECT_TRUE(isWhole(-0.1, 17.0, 6.0));
}

TEST(DrawingPick, TheOutsideOfATubeWinsOverItsHiddenInside) {
    // An upright square tube, 60 wide, with a wall of 4: its inside is a hidden line right beside the outside.
    const auto outside = KernelAdapter::MakeBox(60.0, 60.0, 200.0);
    const auto inside = KernelAdapter::MakeBox(52.0, 52.0, 200.0, {4.0, 4.0, 0.0});
    ASSERT_TRUE(outside.ok && inside.ok);
    const auto tube = KernelAdapter::Boolean(outside.value, inside.value, BooleanOp::Cut);
    ASSERT_TRUE(tube.ok) << tube.error;
    Model model({Body("tube", tube.value)});
    Drawing drawing = NewDrawing();
    View front;
    front.frame = FrameOf(StandardView::Front);
    front.at = {100.0, 100.0};
    front.hiddenLines = true;
    const int id = AddView(drawing, drawing.sheets[0], front);
    const auto& geometry = *model.Geometry(drawing.sheets[0], *FindView(drawing.sheets[0], id));

    const auto widthAt = [&](double u, double reach) {
        const auto anchor = PickAnchor(geometry, {u, 100.0}, reach, true);
        return anchor ? anchor->last.u : -1.0;
    };
    // From afar, both lines are within reach.
    EXPECT_NEAR(widthAt(0.0, 6.0), 0.0, 1.0e-6);
    EXPECT_NEAR(widthAt(2.5, 6.0), 0.0, 1.0e-6) << "a little closer to the inside, the outside is still meant";
    EXPECT_NEAR(widthAt(57.5, 6.0), 60.0, 1.0e-6);
    EXPECT_NEAR(widthAt(4.0, 6.0), 4.0, 1.0e-6) << "right on the hidden line";
    EXPECT_NEAR(widthAt(4.5, 1.0), 4.0, 1.0e-6) << "zoomed in, only the inside is in reach";

    const auto* edge = PickEdge(geometry, {57.5, 100.0}, 6.0, true);
    ASSERT_NE(edge, nullptr);
    EXPECT_TRUE(edge->visible);
    EXPECT_NEAR(NearestOn(*edge, {57.5, 100.0}).u, 60.0, 1.0e-6);
}

TEST(DrawingPick, TheEdgeOfAFlangeIsOneLineOverTheWebBehindIt) {
    // The flange of a column, 200 wide, with its web of 9 behind it. Their lower edges lie on one line.
    const auto flange = KernelAdapter::MakeBox(200.0, 15.0, 800.0);
    const auto web = KernelAdapter::MakeBox(9.0, 170.0, 800.0, {95.5, 15.0, 0.0});
    ASSERT_TRUE(flange.ok && web.ok);
    const auto column = KernelAdapter::Boolean(flange.value, web.value, BooleanOp::Fuse);
    ASSERT_TRUE(column.ok) << column.error;
    Model model({Body("column", column.value)});
    Drawing drawing = NewDrawing();
    View front;
    front.frame = FrameOf(StandardView::Front);
    front.at = {100.0, 100.0};
    const int id = AddView(drawing, drawing.sheets[0], front);
    const auto& view = *FindView(drawing.sheets[0], id);
    const auto& geometry = *model.Geometry(drawing.sheets[0], view);
    for (const double u : {40.0, 94.0, 100.0, 160.0}) {
        const auto anchor = PickAnchor(geometry, {u, 0.0}, 6.0, false);
        ASSERT_TRUE(anchor) << u;
        EXPECT_EQ(anchor->kind, AnchorKind::Whole) << u;
        const auto made = MakeDimension(view, geometry, {*anchor}, {100.0, -50.0});
        ASSERT_TRUE(made.ok) << u << ": " << made.error;
        EXPECT_NEAR(Measure(geometry, made.value).value_or(0.0), 200.0, 1.0e-6) << u;
    }
}

TEST_F(DrawingSets, BaselineStacksFromTheFirstPick) {
    const auto made = MakeDimensionSet(top(), geometry(), {Pick(0, 0), Pick(70, 10), Pick(10, 10), Pick(40, 25)}, {40.0, -12.0}, SetKind::Baseline);
    ASSERT_TRUE(made.ok) << made.error;
    ASSERT_EQ(made.value.size(), 3U);
    const std::array sizes{10.0, 40.0, 70.0};
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_EQ(made.value[i].kind, DimensionKind::Horizontal);
        EXPECT_NEAR(*Measure(geometry(), made.value[i]), sizes[i], 1.0e-6);
        EXPECT_NEAR(made.value[i].textAt.v, -12.0 - static_cast<double>(i) * kDimensionStep, 1.0e-9); // Away from the part
        EXPECT_NEAR(made.value[i].textAt.u, 0.5 * sizes[i], 1.0e-6);
    }
}

TEST_F(DrawingSets, ChainGoesFromOneToTheNext) {
    // In any order, and at the left side of the part.
    const auto made = MakeDimensionSet(top(), geometry(), {Pick(10, 40), Pick(0, 0), Pick(40, 25), Pick(10, 10)}, {-15.0, 20.0}, SetKind::Chain);
    ASSERT_TRUE(made.ok) << made.error;
    ASSERT_EQ(made.value.size(), 3U);
    for (const auto& each : made.value) {
        EXPECT_EQ(each.kind, DimensionKind::Vertical);
        EXPECT_NEAR(each.textAt.u, -15.0, 1.0e-9);
    }
    EXPECT_NEAR(*Measure(geometry(), made.value[0]), 10.0, 1.0e-6);
    EXPECT_NEAR(*Measure(geometry(), made.value[1]), 15.0, 1.0e-6);
    EXPECT_NEAR(*Measure(geometry(), made.value[2]), 15.0, 1.0e-6);
}

TEST_F(DrawingSets, LinesDecideTheDirection) {
    // The upright edges at the left and the right, with the text beside the part.
    const auto made = MakeDimensionSet(top(), geometry(), {Pick(0, 25), Pick(80, 25)}, {100.0, 25.0}, SetKind::Chain);
    ASSERT_TRUE(made.ok) << made.error;
    ASSERT_EQ(made.value.size(), 1U);
    EXPECT_EQ(made.value[0].kind, DimensionKind::Horizontal);
    EXPECT_NEAR(*Measure(geometry(), made.value[0]), 80.0, 1.0e-6);
    EXPECT_FALSE(MakeDimensionSet(top(), geometry(), {Pick(0, 25), Pick(40, 0)}, {100.0, 25.0}, SetKind::Chain).ok);
    EXPECT_FALSE(MakeDimensionSet(top(), geometry(), {Pick(0, 0)}, {100.0, 25.0}, SetKind::Chain).ok);
}

TEST_F(DrawingSets, OrdinatesStartAtZeroAndKeepApart) {
    top().scale = 0.2; // The places are only 2 mm apart on the sheet.
    const auto made = MakeDimensionSet(top(), geometry(), {Pick(0, 0), Pick(10, 10), Pick(40, 25), Pick(70, 10), Pick(80, 0)}, {40.0, -60.0}, SetKind::Ordinate);
    ASSERT_TRUE(made.ok) << made.error;
    ASSERT_EQ(made.value.size(), 5U);
    std::vector<std::string> texts;
    for (const auto& each : made.value) {
        EXPECT_EQ(each.kind, DimensionKind::OrdinateX);
        texts.push_back(DimensionText(each, *Measure(geometry(), each)));
    }
    EXPECT_EQ(texts, (std::vector<std::string>{"0", "10", "40", "70", "80"}));
    for (std::size_t i = 0; i + 1 < made.value.size(); ++i) {
        EXPECT_GT((made.value[i + 1].textAt.u - made.value[i].textAt.u) * 0.2, kTextHeight + 0.5);
    }
    // They are drawn without arrows, upright, and no text covers another.
    for (const auto& each : made.value) {
        AddDimension(drawing, sheet(), each);
    }
    const auto graphics = Show();
    for (const auto& each : sheet().dimensions) {
        EXPECT_TRUE(std::none_of(graphics.fills.begin(), graphics.fills.end(), [&](const Fill& fill) { return fill.owner == each.id; }));
        const auto label = std::find_if(graphics.labels.begin(), graphics.labels.end(), [&](const Label& l) { return l.owner == each.id; });
        ASSERT_NE(label, graphics.labels.end());
        EXPECT_NEAR(label->angle, 0.5 * kPi, 1.0e-9);
    }
}

TEST_F(DrawingSets, AutomaticDimensionsSayEverythingOnce) {
    const auto made = AutoDimensions(top(), geometry(), {}, {});
    std::vector<std::string> texts;
    for (const auto& each : made) {
        texts.push_back(DimensionText(each, *Measure(geometry(), each)));
    }
    std::sort(texts.begin(), texts.end());
    EXPECT_EQ(texts, (std::vector<std::string>{"10", "10", "25", "40", "40", "4X Ø6", "50", "70", "80", "Ø20"}));
    // A second time, there is nothing left to say.
    EXPECT_TRUE(AutoDimensions(top(), geometry(), made, {}).empty());

    AutoOptions ordinates;
    ordinates.places = SetKind::Ordinate;
    ordinates.holes = false;
    const auto numbers = AutoDimensions(top(), geometry(), {}, ordinates);
    EXPECT_EQ(numbers.size(), 5U + 5U); // 0, 10, 40, 70, 80 and 0, 10, 25, 40, 50
    AutoOptions sizes;
    sizes.places.reset();
    EXPECT_EQ(AutoDimensions(top(), geometry(), {}, sizes).size(), 4U);
}

TEST_F(DrawingSets, ArrangingStacksShortOnesInside) {
    auto dimensions = MakeDimensionSet(top(), geometry(), {Pick(0, 0), Pick(80, 0), Pick(10, 10), Pick(40, 25)}, {40.0, -50.0}, SetKind::Baseline).value;
    std::reverse(dimensions.begin(), dimensions.end());
    dimensions[0].textAt = {3.0, -3.0};
    ArrangeDimensions(dimensions, top(), geometry(), true);
    for (const auto& each : dimensions) {
        const double size = *Measure(geometry(), each);
        const int row = size < 20.0 ? 0 : size < 50.0 ? 1 : 2;
        EXPECT_NEAR(each.textAt.v, -kDimensionStart - row * kDimensionStep, 1.0e-6) << size;
        EXPECT_NEAR(each.textAt.u, 0.5 * size, 1.0e-6);
        EXPECT_TRUE(each.clear);
    }
}

TEST_F(DrawingSets, LongLevelNumbersKeepUprightLinesApart) {
    auto dimensions = MakeDimensionSet(top(), geometry(), {Pick(0, 0), Pick(0, 50), Pick(10, 10), Pick(40, 25)}, {-20.0, 25.0}, SetKind::Baseline).value;
    ASSERT_EQ(dimensions.size(), 3U);
    for (auto& each : dimensions) {
        EXPECT_EQ(each.kind, DimensionKind::Vertical);
        each.tolerance = ToleranceKind::Symmetric;
        each.upper = 0.125;
        AddDimension(drawing, sheet(), each);
    }
    const auto isClear = [&]() {
        const auto graphics = Show();
        for (const auto& label : graphics.labels) {
            for (const auto& stroke : graphics.strokes) {
                const bool isUpright = stroke.curve.points.size() == 2 && std::abs(stroke.curve.points[0].u - stroke.curve.points[1].u) < 1.0e-6;
                const double u = stroke.curve.points.front().u;
                const auto [low, high] = std::minmax(stroke.curve.points.front().v, stroke.curve.points.back().v);
                const double middle = label.at.v + 0.5 * label.height;
                if (FindDimension(sheet(), label.owner) && isUpright && low < middle && middle < high && u > label.at.u && u < label.at.u + TextWidth(label.text, label.height)) {
                    return false;
                }
            }
        }
        return true;
    };
    ArrangeDimensions(sheet().dimensions, top(), geometry(), false, DimensionStandard::Asme);
    EXPECT_TRUE(isClear());
}

TEST(DrawingCircles, HolesOnACircleAreRecognized) {
    EXPECT_TRUE(AreOnCircle({{1, 0}, {0, 1}, {-1, 0}, {0, -1}}, 0.01));
    EXPECT_FALSE(AreOnCircle({{1, 0}, {0, 1}, {-1, 0}, {0, -1.1}}, 0.01));
    EXPECT_TRUE(AreOnCircle({{0, 0}, {1, 1}, {3, 3}}, 0.01));
    EXPECT_FALSE(AreOnCircle({{0, 0}, {1, 1}}, 0.01));
}

TEST_F(DrawingSets, OneViewDoesNotRepeatWhatAnotherSays) {
    View front;
    front.frame = FrameOf(StandardView::Front);
    front.at = {100.0, 30.0};
    const int frontId = AddView(drawing, sheet(), front);
    const auto count = [&](int id, DimensionKind kind) {
        return std::count_if(sheet().dimensions.begin(), sheet().dimensions.end(), [&](const Dimension& d) { return d.view == id && d.kind == kind; });
    };
    AutoOptions sizes;
    sizes.places.reset();
    EXPECT_EQ(DimensionViews(drawing, sheet(), {view, frontId}, *model, sizes), 5);
    EXPECT_EQ(count(view, DimensionKind::Horizontal), 1);
    EXPECT_EQ(count(frontId, DimensionKind::Horizontal), 0); // The width is above.
    EXPECT_EQ(count(frontId, DimensionKind::Vertical), 1);
    EXPECT_EQ(DimensionViews(drawing, sheet(), {view, frontId}, *model, sizes), 0);
}

TEST_F(DrawingSets, ExtensionLinesLeaveGapsAtOtherDimensions) {
    auto dimensions = MakeDimensionSet(top(), geometry(), {Pick(0, 0), Pick(40, 25), Pick(80, 0)}, {40.0, -10.0}, SetKind::Baseline).value;
    ASSERT_EQ(dimensions.size(), 2U);
    // The long one lies closer to the part, so the line of the short one has to cross it.
    std::swap(dimensions[0].textAt.v, dimensions[1].textAt.v);
    dimensions[1].textAt.u += 15.0; // Its line is broken at the number.
    const int id = AddDimension(drawing, sheet(), dimensions[0]);
    AddDimension(drawing, sheet(), dimensions[1]);
    const auto count = [&]() {
        const auto graphics = Show();
        return std::count_if(graphics.strokes.begin(), graphics.strokes.end(), [&](const Stroke& s) { return s.owner == id && s.extension; });
    };
    EXPECT_EQ(count(), 2);
    FindDimension(sheet(), id)->clear = true;
    EXPECT_EQ(count(), 3); // The line at the origin only touches the end of the other one.
}

using DrawingRound = SheetTest;

TEST_F(DrawingRound, MeasuresTheSidesOfCircles) {
    auto made = MakeDimension(top(), geometry(), {Pick(10, 10), Pick(40, 25)}, {25.0, -10.0});
    ASSERT_TRUE(made.ok) << made.error;
    auto& d = made.value;
    ASSERT_EQ(d.kind, DimensionKind::Horizontal);
    EXPECT_NEAR(*Measure(geometry(), d), 30.0, 1.0e-6);
    EXPECT_TRUE(IsOnCircle(geometry(), d.anchors[0]));
    d.anchors[0].kind = AnchorKind::Nearest;
    d.anchors[1].kind = AnchorKind::Nearest;
    EXPECT_NEAR(*Measure(geometry(), d), 30.0 - 13.0, 1.0e-6);
    d.anchors[1].kind = AnchorKind::Farthest;
    EXPECT_NEAR(*Measure(geometry(), d), 30.0 - 3.0 + 10.0, 1.0e-6);
    d.kind = DimensionKind::Aligned;
    EXPECT_NEAR(*Measure(geometry(), d), std::hypot(30.0, 15.0) + 7.0, 1.0e-6);
    // From the left edge to the far side of the hole
    auto edge = MakeDimension(top(), geometry(), {Pick(0, 25), Pick(40, 25)}, {20.0, 60.0});
    ASSERT_TRUE(edge.ok) << edge.error;
    edge.value.anchors[1].kind = AnchorKind::Farthest;
    EXPECT_NEAR(*Measure(geometry(), edge.value), 50.0, 1.0e-6);
}

TEST(DrawingArcs, HaveALengthAndAFoldedRadius) {
    // A quarter of a disc of radius 40
    const auto disc = KernelAdapter::MakeCylinder(40.0, 5.0, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}});
    const auto box = KernelAdapter::MakeBox(50.0, 50.0, 5.0);
    const auto quarter = KernelAdapter::Boolean(disc.value, box.value, BooleanOp::Common);
    ASSERT_TRUE(quarter.ok) << quarter.error;
    const Model model({Body("quarter", quarter.value)});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    View top;
    top.frame = FrameOf(StandardView::Top);
    top.at = {100.0, 100.0};
    const View& view = *FindView(sheet, AddView(drawing, sheet, top));
    const auto& geometry = *model.Geometry(sheet, view);
    const double middle = 40.0 * std::sqrt(0.5);
    const auto arc = PickAnchor(geometry, {middle, middle}, 1.0, false);
    ASSERT_TRUE(arc);
    ASSERT_EQ(arc->kind, AnchorKind::Whole);
    auto made = MakeDimension(view, geometry, {*arc}, {15.0, 15.0});
    ASSERT_TRUE(made.ok) << made.error;
    ASSERT_EQ(made.value.kind, DimensionKind::Radius);

    const int id = AddDimension(drawing, sheet, made.value);
    const auto lines = [&]() {
        const auto graphics = Compose(drawing, 0, model, {});
        return std::count_if(graphics.strokes.begin(), graphics.strokes.end(), [&](const Stroke& s) { return s.owner == id; });
    };
    EXPECT_EQ(lines(), 2); // Before and behind the number
    FindDimension(sheet, id)->jog = true;
    EXPECT_EQ(lines(), 4);
    drawing.standard = DimensionStandard::Iso; // The number is above an unbroken line.
    EXPECT_EQ(lines(), 3);
    FindDimension(sheet, id)->jog = false;
    EXPECT_EQ(lines(), 1);

    auto& d = *FindDimension(sheet, id);
    d.kind = DimensionKind::ArcLength;
    d.prefix.clear();
    d.textAt = {40.0, 40.0};
    EXPECT_NEAR(*Measure(geometry, d), 0.5 * kPi * 40.0, 1.0e-4);
    const auto place = Locate(geometry, *arc);
    ASSERT_TRUE(place);
    EXPECT_NEAR(std::remainder(place->start, 2.0 * kPi), 0.0, 1.0e-6);
    EXPECT_NEAR(place->sweep, 0.5 * kPi, 1.0e-6);
    const auto graphics = Compose(drawing, 0, model, {});
    EXPECT_TRUE(std::any_of(graphics.strokes.begin(), graphics.strokes.end(), [&](const Stroke& s) {
        return s.owner == id && s.curve.kind == Curve::Kind::Arc && std::abs(s.curve.radius - std::hypot(40.0, 40.0)) < 1.0e-6 && std::abs(s.curve.sweep - 0.5 * kPi) < 1.0e-6;
    }));
}

using DrawingCenters = SheetTest;

TEST_F(DrawingCenters, FollowTheModelAndGoWithTheView) {
    top().centerMarks = false;
    const auto strokes = [&](int id) {
        std::vector<Stroke> out;
        for (const auto& stroke : Show().strokes) {
            if (stroke.owner == id) {
                out.push_back(stroke);
            }
        }
        return out;
    };
    const int mark = AddCenter(drawing, sheet(), {0, view, CenterKind::Mark, {Pick(40, 25)}});
    ASSERT_EQ(strokes(mark).size(), 2U);
    EXPECT_EQ(strokes(mark)[0].pen, Pen::Center);
    EXPECT_NEAR(strokes(mark)[0].curve.points[0].v, 125.0, 1.0e-6);

    // Midway between the upper and the lower edge
    const int line = AddCenter(drawing, sheet(), {0, view, CenterKind::Line, {Pick(25, 0), Pick(25, 50)}});
    ASSERT_EQ(strokes(line).size(), 1U);
    const auto midway = strokes(line);
    for (const auto& p : midway[0].curve.points) {
        EXPECT_NEAR(p.v, 125.0, 1.0e-6);
    }
    EXPECT_NEAR(std::abs(strokes(line)[0].curve.points[0].u - strokes(line)[0].curve.points[1].u), 85.0, 1.0e-6);

    const int pattern = AddCenter(drawing, sheet(), {0, view, CenterKind::Pattern, {Pick(10, 10), Pick(70, 10), Pick(70, 40), Pick(10, 40)}});
    const auto circle = strokes(pattern);
    ASSERT_EQ(circle.size(), 1U + 2U + 4U);
    EXPECT_NEAR(circle[0].curve.radius, std::hypot(30.0, 15.0), 1.0e-6);
    EXPECT_NEAR(circle[0].curve.center.u, 140.0, 1.0e-6);

    // Without the edges, the lines stay where they were and say that they are lost.
    for (auto& center : sheet().centers) {
        RememberPlaces(geometry(), center.anchors);
    }
    const Model other({Body("other", KernelAdapter::MakeBox(80.0, 50.0, 10.0).value)});
    const auto lost = Compose(drawing, 0, other, info);
    EXPECT_EQ(lost.lost, (std::vector<int>{mark, line, pattern}));

    Remove(sheet(), view);
    EXPECT_TRUE(sheet().centers.empty());
}

/// A flat pattern of 100 x 40 with a round hole and two bends.
FlatSheet Bracket() {
    FlatSheet flat;
    flat.body = "bracket";
    flat.outline = {Line({0, 0}, {100, 0}), Line({100, 0}, {100, 40}), Line({100, 40}, {0, 40}), Line({0, 40}, {0, 0}), Arc({50, 20}, 5.0, 0.0, 2.0 * kPi)};
    flat.bends = {{"bend_1", 90.0, 2.0, true, 0.44, 4.3, {{{30, 0}, {30, 40}}}}, {"bend_2", 45.0, 3.0, false, 0.44, 3.4, {{{70, 0}, {70, 40}}}}};
    return flat;
}

TEST(DrawingFlatPatterns, ShowBendsWithNotesOrATable) {
    const Model model({Body("bracket", KernelAdapter::MakeBox(50.0, 40.0, 2.0).value)}, {}, {}, {Bracket()});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    View flat;
    flat.flat = "bracket";
    flat.frame = FrameOf(StandardView::Top);
    flat.at = {100.0, 100.0};
    const int id = AddView(drawing, sheet, flat);
    const auto& geometry = *model.Geometry(sheet, *FindView(sheet, id));
    EXPECT_EQ(geometry.error, "");
    EXPECT_NEAR(geometry.high.u, 100.0, 1.0e-9);
    ASSERT_EQ(geometry.holes.size(), 1U);

    const auto texts = [&]() {
        std::vector<std::string> out;
        for (const auto& label : Compose(drawing, 0, model, {}).labels) {
            if (label.owner != 0) {
                out.push_back(label.text);
            }
        }
        return out;
    };
    const auto has = [&](const std::string& text) {
        const auto all = texts();
        return std::find(all.begin(), all.end(), text) != all.end();
    };
    EXPECT_TRUE(has("UP 90° R2"));
    EXPECT_TRUE(has("DOWN 45° R3"));

    // A dimension between a bend and the edge
    const auto edge = PickAnchor(geometry, {0.0, 20.0}, 1.0, false);
    const auto bend = PickAnchor(geometry, {30.0, 20.0}, 1.0, false);
    ASSERT_TRUE(edge && bend);
    const auto made = MakeDimension(*FindView(sheet, id), geometry, {*edge, *bend}, {15.0, -10.0});
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_NEAR(*Measure(geometry, made.value), 30.0, 1.0e-9);

    AddTable(drawing, sheet, {0, TableKind::Bends, TablePlace(sheet, TableKind::Bends), id, {}, {}});
    EXPECT_FALSE(has("UP 90° R2")); // The table says it now.
    EXPECT_TRUE(has("B1"));
    EXPECT_TRUE(has("DOWN"));
    EXPECT_TRUE(has("0.44"));

    // The same drawing without the sheet metal part
    const Model other({Body("bracket", KernelAdapter::MakeBox(50.0, 40.0, 2.0).value)});
    EXPECT_FALSE(Compose(drawing, 0, other, {}).errors.empty());
}

TEST_F(DrawingSets, ShadedViewsShowTheColorOfThePart) {
    auto body = Body("plate", Drilled(KernelAdapter::MakeBox(80.0, 50.0, 10.0).value, 40.0, 25.0, 10.0));
    body.color = {1.0, 0.0, 0.0};
    const Model red({body});
    top().shaded = true;
    const auto pixels = red.Shading(sheet(), top());
    ASSERT_TRUE(pixels);
    EXPECT_EQ(pixels->width, 640);
    EXPECT_EQ(pixels->height, 400);
    const auto at = [](const Raster& raster, double u, double v) {
        const auto column = static_cast<std::size_t>(u * raster.width);
        const auto row = static_cast<std::size_t>(v * raster.height);
        return raster.pixels.data() + 4U * (row * static_cast<std::size_t>(raster.width) + column);
    };
    EXPECT_GT(at(*pixels, 0.1, 0.1)[0], 150);
    EXPECT_EQ(at(*pixels, 0.1, 0.1)[1], 0);
    EXPECT_EQ(at(*pixels, 0.1, 0.1)[3], 255);
    EXPECT_EQ(at(*pixels, 0.5, 0.5)[3], 0); // The hole goes through.
    EXPECT_EQ(red.Shading(sheet(), top()), pixels); // It is worked out once.

    const auto graphics = Compose(drawing, 0, red, info);
    ASSERT_EQ(graphics.pictures.size(), 1U);
    EXPECT_NEAR(graphics.pictures[0].low.u, 100.0, 1.0e-6);
    EXPECT_NEAR(graphics.pictures[0].high.v, 150.0, 1.0e-6);

    // A break takes its part out of the picture too.
    ASSERT_TRUE(AddBreak(top(), {55.0, 25.0}, {75.0, 25.0}));
    const auto shorter = red.Shading(sheet(), top());
    EXPECT_NEAR(shorter->width, 8.0 * 64.0, 1.0);
    EXPECT_EQ(at(*shorter, 57.0 / 64.0, 0.5)[3], 0); // Between the break lines
    EXPECT_EQ(at(*shorter, 62.0 / 64.0, 0.5)[3], 255);

    // A detail is round.
    View detail;
    detail.kind = ViewKind::Detail;
    detail.parent = view;
    detail.scale = 2.0;
    detail.shaded = true;
    detail.detailCenter = {10.0, 10.0};
    detail.detailRadius = 8.0;
    const int id = AddView(drawing, sheet(), detail);
    const auto round = red.Shading(sheet(), *FindView(sheet(), id));
    ASSERT_TRUE(round);
    EXPECT_EQ(at(*round, 0.02, 0.02)[3], 0);
    EXPECT_EQ(at(*round, 0.5, 0.5)[3], 255);
}

TEST(DrawingBalloons, AreAddedAlignedAndNumbered) {
    std::vector<ModelBody> bodies;
    DocumentInfo info;
    for (int i = 0; i < 4; ++i) {
        const auto box = KernelAdapter::MakeBox(20.0, 20.0, 10.0, {30.0 * i, i % 2 == 0 ? 0.0 : 40.0, 0.0});
        ASSERT_TRUE(box.ok) << box.error;
        bodies.push_back(Body("part" + std::to_string(i), box.value));
    }
    info.parts = {{{"part3"}, "1", "D", ""}, {{"part2"}, "2", "C", ""}, {{"part0", "part1"}, "3", "A", ""}};
    const Model model(bodies);
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    View top;
    top.frame = FrameOf(StandardView::Top);
    top.at = {100.0, 100.0};
    const View view = *FindView(sheet, AddView(drawing, sheet, top));
    const auto& geometry = *model.Geometry(sheet, view);
    EXPECT_EQ(AddBalloons(drawing, sheet, view, geometry, info), 3); // Equal parts share one.
    EXPECT_EQ(AddBalloons(drawing, sheet, view, geometry, info), 0);

    AlignBalloons(sheet, view, geometry, BalloonSide::Above);
    double last = -1.0e9;
    std::vector<const Symbol*> row;
    for (const auto& symbol : sheet.symbols) {
        EXPECT_NEAR(symbol.at.v, sheet.symbols[0].at.v, 1.0e-9);
        EXPECT_GT(symbol.at.v, ToSheet(view, geometry.high).v);
        row.push_back(&symbol);
    }
    std::sort(row.begin(), row.end(), [](const Symbol* a, const Symbol* b) { return a->at.u < b->at.u; });
    for (const auto* symbol : row) {
        EXPECT_GT(symbol->at.u - last, 11.0);
        last = symbol->at.u;
    }

    NumberByBalloons(drawing, sheet, view, geometry, info);
    const auto graphics = Compose(drawing, 0, model, info);
    for (std::size_t i = 0; i < row.size(); ++i) {
        const auto label = std::find_if(graphics.labels.begin(), graphics.labels.end(), [&](const Label& l) { return l.owner == row[i]->id; });
        ASSERT_NE(label, graphics.labels.end());
        EXPECT_EQ(label->text, std::to_string(i + 1));
    }
    EXPECT_EQ(InOrder(info.parts, drawing.partOrder)[0].name, "A");

    AlignBalloons(sheet, view, geometry, BalloonSide::Around);
    for (const auto& symbol : sheet.symbols) {
        const auto at = FromSheet(view, symbol.at);
        EXPECT_TRUE(at.u < geometry.low.u || at.u > geometry.high.u || at.v < geometry.low.v || at.v > geometry.high.v);
    }
}

TEST_F(DrawingSets, WhatTheUserDrawsIsShownAndSaved) {
    AddSketch(drawing, sheet(), {0, 0, SketchKind::Line, {{20, 20}, {40, 20}, {40, 40}}, SketchStyle::Dashed});
    AddSketch(drawing, sheet(), {0, 0, SketchKind::Rectangle, {{20, 50}, {40, 60}}, SketchStyle::Thick});
    AddSketch(drawing, sheet(), {0, 0, SketchKind::Circle, {{60, 30}, {65, 30}}});
    const int arc = AddSketch(drawing, sheet(), {0, 0, SketchKind::Arc, {{100, 20}, {110, 30}, {100, 40}}});
    const int cloud = AddSketch(drawing, sheet(), {0, view, SketchKind::Cloud, {{5, 5}, {30, 20}}, SketchStyle::Thin, "B"});
    AddSketch(drawing, sheet(), {0, 0, SketchKind::Tag, {{200, 50}}, SketchStyle::Thin, "C"});
    AddPicture(drawing, sheet(), {0, {15, 15}, 30.0, 20.0, std::make_shared<const std::string>("iVBORw0KGgo=")});
    AddTable(drawing, sheet(), {0, TableKind::Custom, TablePlace(sheet(), TableKind::Custom), 0, {}, {}, {}, 1.0, {{"SIZE", "TORQUE"}, {"M8", "25 Nm"}}});
    AddCenter(drawing, sheet(), {0, view, CenterKind::Mark, {Pick(40, 25)}});
    drawing.partOrder = {"plate"};
    auto set = MakeDimensionSet(top(), geometry(), {Pick(0, 0), Pick(10, 10)}, {5.0, -10.0}, SetKind::Ordinate);
    ASSERT_TRUE(set.ok) << set.error;
    set.value[1].clear = true;
    AddDimension(drawing, sheet(), set.value[1]);
    top().shaded = true;

    const auto graphics = Show();
    EXPECT_EQ(TextsOf(graphics, cloud), std::vector<std::string>{"B"});
    const auto bow = std::find_if(graphics.strokes.begin(), graphics.strokes.end(), [&](const Stroke& s) { return s.owner == arc; });
    ASSERT_NE(bow, graphics.strokes.end());
    EXPECT_NEAR(bow->curve.radius, 10.0, 1.0e-9);
    EXPECT_NEAR(bow->curve.start, -0.5 * kPi, 1.0e-9);
    EXPECT_NEAR(bow->curve.sweep, kPi, 1.0e-9);
    // The bows of a cloud go to the outside.
    for (const auto& stroke : graphics.strokes) {
        if (stroke.owner == cloud && stroke.curve.kind == Curve::Kind::Arc) {
            const auto middle = stroke.curve.points[stroke.curve.points.size() / 2];
            EXPECT_TRUE(middle.u < 105.0 || middle.u > 130.0 || middle.v < 105.0 || middle.v > 120.0);
        }
    }
    EXPECT_EQ(graphics.pictures.size(), 2U);

    const auto read = Parse(Serialize(drawing));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(Serialize(read.value), Serialize(drawing));
    EXPECT_EQ(*read.value.sheets[0].pictures[0].data, "iVBORw0KGgo=");
    EXPECT_EQ(read.value.sheets[0].tables[0].cells[1][1], "25 Nm");

    // A template keeps what does not belong to the model, such as a logo.
    const auto form = MakeTemplate(drawing, sheet());
    EXPECT_EQ(form.sheets[0].sketches.size(), 4U);
    EXPECT_EQ(form.sheets[0].pictures.size(), 1U);
    EXPECT_EQ(form.sheets[0].tables.size(), 1U);

    const auto before = FindSketch(sheet(), arc)->points[0];
    ResizeSheet(sheet(), sheet().width + 20.0, sheet().height);
    EXPECT_NEAR(FindSketch(sheet(), arc)->points[0].u, before.u + 10.0, 1.0e-9);
    EXPECT_NEAR(FindSketch(sheet(), cloud)->points[0].u, 5.0, 1.0e-9);
    Remove(sheet(), view);
    EXPECT_FALSE(HasItem(sheet(), cloud));
    EXPECT_TRUE(HasItem(sheet(), arc));
}

TEST(DrawingFile, RefusesIncompleteItems) {
    const auto base = Serialize(NewDrawing());
    const auto with = [&](const std::string& list, const std::string& item) {
        auto text = base;
        const std::string empty = "\"" + list + "\":[]";
        const auto at = text.find(empty);
        EXPECT_NE(at, std::string::npos) << list;
        text.replace(at, empty.size(), "\"" + list + "\":[" + item + "]");
        const auto next = text.find("\"nextId\":2");
        EXPECT_NE(next, std::string::npos);
        text.replace(next, 10, "\"nextId\":9");
        return Parse(text).ok;
    };
    EXPECT_TRUE(with("sketches", R"({"id":3,"view":0,"kind":"circle","points":[[1,1],[2,2]],"style":"thin","text":""})"));
    EXPECT_FALSE(with("sketches", R"({"id":3,"view":0,"kind":"circle","points":[[1,1]],"style":"thin","text":""})"));
    EXPECT_FALSE(with("sketches", R"({"id":3,"view":7,"kind":"circle","points":[[1,1],[2,2]],"style":"thin","text":""})"));
    EXPECT_FALSE(with("pictures", R"({"id":3,"at":[1,1],"width":0,"height":5,"data":"AAAA"})"));
    EXPECT_FALSE(with("centers", R"({"id":3,"view":0,"kind":"line","anchors":[]})"));
    EXPECT_FALSE(with("tables", R"({"id":3,"view":0,"kind":"custom","at":[1,1],"origin":[0,0],"revisions":[],"cells":[["A","B"],["C"]]})"));
}

TEST(DrawingItems, PartsKeepTheNumbersOfTheBillOfMaterials) {
    std::vector<spark3d::drawing::Part> parts{{{"a"}, "1", "A", "", 1, "5"}, {{"b"}, "2", "B", "", 3, ""}};
    EXPECT_EQ(spark3d::drawing::ItemOf(parts, 0), "5");
    EXPECT_EQ(spark3d::drawing::ItemOf(parts, 1), "2");
    parts = spark3d::drawing::InOrder(parts, {"b", "a"}); // A drawing that was numbered by itself
    EXPECT_EQ(spark3d::drawing::ItemOf(parts, 0), "1");
    EXPECT_EQ(parts[0].name, "B");
    EXPECT_EQ(spark3d::drawing::ItemOf(parts, 1), "2");
}

TEST(DrawingAutomaticSizes, AThinFootAtTheFarEndGetsItsThickness) {
    // An L whose foot of 8 mm is at the right: the size of the step alone would only say 32.
    const auto whole = KernelAdapter::MakeBox(40.0, 40.0, 20.0).value;
    const auto off = KernelAdapter::MakeBox(32.0, 32.0, 20.0, {0.0, 8.0, 0.0});
    const auto bracket = KernelAdapter::Boolean(whole, off.value, BooleanOp::Cut);
    ASSERT_TRUE(bracket.ok) << bracket.error;
    Model model({Body("bracket", bracket.value)});
    Drawing drawing = NewDrawing();
    auto& sheet = drawing.sheets[0];
    View top;
    top.frame = FrameOf(StandardView::Top);
    top.at = {100.0, 100.0};
    const int id = AddView(drawing, sheet, top);
    const auto geometry = model.Geometry(sheet, *FindView(sheet, id));
    std::vector<double> across;
    for (const auto& each : AutoDimensions(*FindView(sheet, id), *geometry, {}, {})) {
        if (each.kind == DimensionKind::Horizontal) {
            across.push_back(Measure(*geometry, each).value_or(0.0));
        }
    }
    std::sort(across.begin(), across.end());
    ASSERT_EQ(across.size(), 2U);
    EXPECT_NEAR(across[0], 8.0, 1.0e-6);
    EXPECT_NEAR(across[1], 40.0, 1.0e-6);
}

} // namespace
