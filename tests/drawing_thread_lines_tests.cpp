// The lines that stand for threads in the views of a drawing.

#include "spark3d/drawing/drawing.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/drawing/view_geometry.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d::drawing;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec2;
using Kind = ThreadLine::Kind;

int RoundFace(const Shape& shape, double radius) {
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        const auto wall = spark3d::kernel::DescribeCylinderFace(shape, face.index);
        if (wall && std::abs(wall.value.radius - radius) < 1.0e-9) {
            return face.index;
        }
    }
    return -1;
}

/// Adds a view and returns what it shows.
struct Page {
    explicit Page(ModelBody body) : model({std::move(body)}) {}
    Page(std::vector<ModelBody> bodies) : model(std::move(bodies)) {}

    int Add(View view) {
        view.at = {150.0, 150.0};
        return AddView(drawing, drawing.sheets[0], std::move(view));
    }
    int Add(StandardView side) {
        View view;
        view.frame = FrameOf(side);
        return Add(view);
    }
    [[nodiscard]] const ViewGeometry& Of(int id) const { return *model.Geometry(drawing.sheets[0], *FindView(drawing.sheets[0], id)); }

    Drawing drawing = NewDrawing();
    Model model;
};

std::vector<ThreadLine> Lines(const ViewGeometry& geometry, Kind kind, bool hidden) {
    std::vector<ThreadLine> out;
    std::copy_if(geometry.threadLines.begin(), geometry.threadLines.end(), std::back_inserter(out), [&](const ThreadLine& line) { return line.kind == kind && line.hidden == hidden; });
    return out;
}

double LengthOf(const std::vector<ThreadLine>& lines) {
    double length = 0.0;
    for (const auto& line : lines) {
        const auto& points = line.curve.points;
        length += line.kind == Kind::Round ? line.curve.sweep * line.curve.radius : std::hypot(points.back().u - points.front().u, points.back().v - points.front().v);
    }
    return length;
}

/// M10 x 1.5 on the lower 20 of a shaft that is 40 long
ModelBody Shaft() {
    const Shape shape = KernelAdapter::MakeCylinder(5.0, 40.0, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}).value;
    ModelBody body{"shaft", shape, {}};
    body.threads = {{RoundFace(shape, 5.0), 1.5, 20.0}};
    return body;
}

/// A block of 40 x 40 x 20 with a hole of 6.8 from above, 15 deep, and M8 x 1.25 in its upper `length`. 0 threads all.
ModelBody Block(double length) {
    const auto drill = KernelAdapter::MakeCylinder(3.4, 20.0, {{0.0, 0.0, 5.0}, {0.0, 0.0, 1.0}});
    const Shape shape = KernelAdapter::Boolean(KernelAdapter::MakeBox(40.0, 40.0, 20.0, {-20.0, -20.0, 0.0}).value, drill.value, BooleanOp::Cut).value;
    ModelBody body{"block", shape, {}};
    ModelThread thread{RoundFace(shape, 3.4), 1.25, length};
    const auto wall = spark3d::kernel::DescribeCylinderFace(shape, thread.face);
    thread.fromFarEnd = wall.value.axis.direction.z > 0.0;
    body.threads = {thread};
    return body;
}

View CutInTheMiddle(int parent) {
    View view;
    view.kind = ViewKind::Section;
    view.parent = parent;
    view.direction = {0.0, -1.0};
    view.cutFrom = {-30.0, 0.0};
    view.cutTo = {30.0, 0.0};
    return view;
}

constexpr double kCore = 5.0 - 0.5 * 1.0825 * 1.5;
constexpr double kOutside = 3.4 + 0.5 * 1.0825 * 1.25;

TEST(DrawingThreads, ShaftFromTheSide) {
    Page page(Shaft());
    const auto& front = page.Of(page.Add(StandardView::Front));
    ASSERT_EQ(front.error, "");
    const auto side = Lines(front, Kind::Side, false);
    ASSERT_EQ(side.size(), 2U);
    EXPECT_NEAR(LengthOf(side), 40.0, 1.0e-6);
    EXPECT_NEAR(std::abs(side[0].curve.points.front().u), kCore, 1.0e-6);
    const auto end = Lines(front, Kind::End, false);
    ASSERT_EQ(end.size(), 1U);
    EXPECT_NEAR(LengthOf(end), 10.0, 1.0e-6);
    EXPECT_NEAR(end[0].curve.points.front().v, 20.0, 1.0e-6);
    EXPECT_TRUE(Lines(front, Kind::Side, true).empty());
}

TEST(DrawingThreads, ShaftAlongItsAxis) {
    Page page(Shaft());
    const auto& bottom = page.Of(page.Add(StandardView::Bottom));
    ASSERT_EQ(bottom.threadLines.size(), 1U);
    EXPECT_FALSE(bottom.threadLines[0].hidden);
    EXPECT_NEAR(bottom.threadLines[0].curve.radius, kCore, 1.0e-6);
    EXPECT_NEAR(bottom.threadLines[0].curve.sweep, 2.0 * std::numbers::pi, 1.0e-6);
    const auto& top = page.Of(page.Add(StandardView::Top));
    ASSERT_EQ(top.threadLines.size(), 1U);
    EXPECT_TRUE(top.threadLines[0].hidden) << "The smooth part is in front of it";
}

TEST(DrawingThreads, WhatStandsInFrontHidesThem) {
    // A plate in front of the lower 10 of the shaft
    ModelBody plate{"plate", KernelAdapter::MakeBox(40.0, 2.0, 30.0, {-20.0, -20.0, -20.0}).value, {}};
    Page page({Shaft(), plate});
    const auto& front = page.Of(page.Add(StandardView::Front));
    EXPECT_NEAR(LengthOf(Lines(front, Kind::Side, false)), 20.0, 5.0e-3);
    EXPECT_NEAR(LengthOf(Lines(front, Kind::Side, true)), 20.0, 5.0e-3);
}

TEST(DrawingThreads, BlindHole) {
    Page page(Block(12.0));
    const int top = page.Add(StandardView::Top);
    const auto round = Lines(page.Of(top), Kind::Round, false);
    ASSERT_EQ(round.size(), 1U);
    EXPECT_NEAR(round[0].curve.radius, kOutside, 1.0e-6);
    EXPECT_EQ(Lines(page.Of(page.Add(StandardView::Bottom)), Kind::Round, true).size(), 1U);

    const auto& front = page.Of(page.Add(StandardView::Front));
    EXPECT_NEAR(LengthOf(Lines(front, Kind::Side, true)), 24.0, 1.0e-6);
    EXPECT_NEAR(LengthOf(Lines(front, Kind::End, true)), 2.0 * kOutside, 1.0e-6);
    EXPECT_TRUE(Lines(front, Kind::Side, false).empty());

    const auto& cut = page.Of(page.Add(CutInTheMiddle(top)));
    ASSERT_EQ(cut.error, "");
    const auto side = Lines(cut, Kind::Side, false);
    ASSERT_EQ(side.size(), 2U);
    EXPECT_NEAR(LengthOf(side), 24.0, 1.0e-6);
    EXPECT_NEAR(std::abs(side[0].curve.points.front().u), kOutside, 1.0e-6);
    const auto end = Lines(cut, Kind::End, false);
    ASSERT_EQ(end.size(), 1U);
    EXPECT_NEAR(end[0].curve.points.front().v, 8.0, 1.0e-6);
    EXPECT_TRUE(Lines(cut, Kind::Side, true).empty());
}

TEST(DrawingThreads, ThreadDownToTheBottomEndsThere) {
    Page page(Block(0.0));
    const auto end = Lines(page.Of(page.Add(StandardView::Front)), Kind::End, true);
    ASSERT_EQ(end.size(), 1U);
    EXPECT_NEAR(end[0].curve.points.front().v, 5.0, 1.0e-6);
}

TEST(DrawingThreads, SectionBesideTheAxisIsNarrower) {
    Page page(Block(12.0));
    const int top = page.Add(StandardView::Top);
    auto view = CutInTheMiddle(top);
    view.cutFrom.v = view.cutTo.v = 2.0;
    const auto side = Lines(page.Of(page.Add(view)), Kind::Side, false);
    ASSERT_EQ(side.size(), 2U);
    EXPECT_NEAR(std::abs(side[0].curve.points.front().u), std::sqrt(kOutside * kOutside - 4.0), 1.0e-6);
    // In front of the hole, the section still hides it. Behind the hole, it is gone.
    view.cutFrom.v = view.cutTo.v = -10.0;
    EXPECT_EQ(Lines(page.Of(page.Add(view)), Kind::Side, true).size(), 2U);
    view.cutFrom.v = view.cutTo.v = 10.0;
    EXPECT_TRUE(page.Of(page.Add(view)).threadLines.empty());
}

TEST(DrawingThreads, BreakOutShowsThem) {
    Page page(Block(12.0));
    const int front = page.Add(StandardView::Front);
    FindView(page.drawing.sheets[0], front)->breakOuts = {{{{-8.0, 14.0}, {8.0, 14.0}, {8.0, 25.0}, {-8.0, 25.0}}, false}};
    const auto& lines = page.Of(front);
    ASSERT_EQ(lines.error, "");
    EXPECT_NEAR(LengthOf(Lines(lines, Kind::Side, false)), 12.0, 0.01) << "Two times from 14 to 20";
    EXPECT_NEAR(LengthOf(Lines(lines, Kind::Side, true)), 12.0, 0.01) << "The rest";
}

TEST(DrawingThreads, TurnWithASlantedSection) {
    auto body = Block(12.0);
    Page page(body);
    const int top = page.Add(StandardView::Top);
    auto view = CutInTheMiddle(top);
    // From a corner of the block to the hole, and on from there at 45 degrees
    view.cutFrom = {-30.0, 0.0};
    view.cutBends = {{-10.0, 0.0}, {-9.0, 0.0}};
    view.cutTo = {21.0, -30.0};
    EXPECT_TRUE(IsUnfolded(view));
    EXPECT_EQ(page.Of(page.Add(view)).error, "");

    view.cutBends = {{-10.0, 10.0}};
    view.cutFrom = {-30.0, 10.0};
    view.cutTo = {20.0, -20.0};
    // The line meets the axis of the hole after sqrt(200) of its second stretch when that has 45 degrees.
    const auto& cut = page.Of(page.Add(view));
    ASSERT_EQ(cut.error, "");
    const auto side = Lines(cut, Kind::Side, false);
    ASSERT_EQ(side.size(), 2U);
    const double at = 0.5 * (side[0].curve.points.front().u + side[1].curve.points.front().u);
    EXPECT_NEAR(at, -10.0 + std::sqrt(200.0), 1.0e-6);
    EXPECT_NEAR(LengthOf(side), 24.0, 1.0e-6);
}

TEST(DrawingThreads, FollowTheStandard) {
    Page page(Shaft());
    const int front = page.Add(StandardView::Front);
    const int bottom = page.Add(StandardView::Bottom);
    const auto count = [&](int owner, Pen pen) {
        const auto out = Compose(page.drawing, 0, page.model, {});
        return std::count_if(out.strokes.begin(), out.strokes.end(), [&](const Stroke& stroke) { return stroke.owner == owner && stroke.pen == pen; });
    };
    page.drawing.standard = DimensionStandard::Asme;
    EXPECT_EQ(count(front, Pen::Hidden), 2);
    EXPECT_EQ(count(bottom, Pen::Hidden), 1);
    page.drawing.standard = DimensionStandard::Iso;
    EXPECT_EQ(count(front, Pen::Hidden), 0);
    EXPECT_EQ(count(front, Pen::Thin), 2);
    const auto out = Compose(page.drawing, 0, page.model, {});
    const auto circle = std::find_if(out.strokes.begin(), out.strokes.end(), [&](const Stroke& stroke) { return stroke.owner == bottom && stroke.pen == Pen::Thin; });
    ASSERT_NE(circle, out.strokes.end());
    EXPECT_LT(circle->curve.sweep, 1.5 * std::numbers::pi) << "ISO leaves a part of it open";

    FindView(page.drawing.sheets[0], front)->threads = false;
    EXPECT_EQ(count(front, Pen::Thin), 0);
    const auto read = Parse(Serialize(page.drawing));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_FALSE(FindView(read.value.sheets[0], front)->threads);
    EXPECT_TRUE(FindView(read.value.sheets[0], bottom)->threads);
}

TEST(DrawingThreads, DetailsAndCropsKeepTheirPart) {
    Page page(Shaft());
    const int front = page.Add(StandardView::Front);
    FindView(page.drawing.sheets[0], front)->crop = Region{false, {-10.0, 10.0}, {10.0, 30.0}};
    const auto& lines = page.Of(front);
    EXPECT_NEAR(LengthOf(Lines(lines, Kind::Side, false)), 20.0, 1.0e-6);
    EXPECT_EQ(Lines(lines, Kind::End, false).size(), 1U);
}

TEST(DrawingThreads, NoLinesWhereTheGrooveIsCut) {
    auto body = Shaft();
    body.threads[0].isCut = true;
    Page page(body);
    const auto& front = page.Of(page.Add(StandardView::Front));
    EXPECT_TRUE(front.threadLines.empty());
    EXPECT_EQ(front.threads.size(), 1U) << "Notes still know its name";
}

} // namespace
