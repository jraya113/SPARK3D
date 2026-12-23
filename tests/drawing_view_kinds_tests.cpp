// Sections with bends, half sections, rectangular details, draft views, overlays and automatic center lines.

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/drawing/view_geometry.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace {

using namespace spark3d::drawing;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;

ModelBody Body(const std::string& id, const Shape& shape) {
    ModelBody body{id, shape, {}};
    for (std::size_t i = 0; i < KernelAdapter::EnumerateEdges(shape).size(); ++i) {
        body.edgeIds.push_back("edge" + std::to_string(i));
    }
    return body;
}

Shape Drilled(Shape shape, const std::vector<Vec2>& holes, double radius) {
    for (const auto& at : holes) {
        const auto drill = KernelAdapter::MakeCylinder(radius, 200.0, {{at.u, at.v, -100.0}, {0.0, 0.0, 1.0}});
        auto cut = KernelAdapter::Boolean(shape, drill.value, BooleanOp::Cut);
        EXPECT_TRUE(cut.ok) << cut.error;
        shape = cut.value;
    }
    return shape;
}

/// 60 wide, 40 deep and 20 high, with holes of diameter 8 at (15, 10) and (45, 30).
Shape Plate() { return Drilled(KernelAdapter::MakeBox(60.0, 40.0, 20.0).value, {{15.0, 10.0}, {45.0, 30.0}}, 4.0); }

/// Diameter 40 outside and 20 inside, 30 high, around the z axis.
Shape Tube() { return Drilled(KernelAdapter::MakeCylinder(20.0, 30.0, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}).value, {{0.0, 0.0}}, 10.0); }

View Seen(StandardView side) {
    View view;
    view.frame = FrameOf(side);
    view.at = {100.0, 150.0};
    return view;
}

View Section(int parent, std::vector<Vec2> line, Vec2 direction) {
    View view;
    view.kind = ViewKind::Section;
    view.parent = parent;
    view.scaleOfParent = true;
    view.direction = direction;
    view.at = {100.0 + 80.0 * direction.u, 150.0 + 80.0 * direction.v};
    view.cutFrom = line.front();
    view.cutTo = line.back();
    view.cutBends.assign(line.begin() + 1, line.end() - 1);
    return view;
}

/// The area that is hatched between two places along the view.
double Hatched(const ViewGeometry& geometry, double from, double to) {
    constexpr double kSpacing = 0.25;
    double length = 0.0;
    for (const auto& face : geometry.cuts) {
        for (const auto& [a, b] : Hatch(geometry, face, kSpacing)) {
            const double low = std::max(from, std::min(a.u, b.u));
            const double high = std::min(to, std::max(a.u, b.u));
            length += std::max(0.0, high - low) * std::numbers::sqrt2; // The lines have 45 degrees.
        }
    }
    return length * kSpacing;
}

/// The length of the upright lines at this place.
double UprightAt(const ViewGeometry& geometry, double u, LineClass line = LineClass::Visible) {
    double length = 0.0;
    for (const auto& drawn : geometry.curves) {
        const auto& points = drawn.curve.points;
        if (drawn.line == line && std::abs(points.front().u - u) < 1.0e-3 && std::abs(points.back().u - u) < 1.0e-3) {
            length += std::abs(points.back().v - points.front().v);
        }
    }
    return length;
}

struct Fixture {
    explicit Fixture(const Shape& shape, StandardView side = StandardView::Top) : model({Body("body", shape)}) {
        first = AddView(drawing, sheet(), Seen(side));
    }
    Sheet& sheet() { return drawing.sheets[0]; }
    const ViewGeometry& Of(int id) { return *model.Geometry(sheet(), *FindView(sheet(), id)); }

    Drawing drawing = NewDrawing();
    Model model;
    int first = 0;
};

TEST(DrawingBentSections, StepsFromOneHoleToTheOther) {
    Fixture f(Plate());
    const int id = AddView(f.drawing, f.sheet(), Section(f.first, {{-5.0, 10.0}, {30.0, 10.0}, {30.0, 30.0}, {65.0, 30.0}}, {0.0, -1.0}));
    const auto& cut = f.Of(id);
    ASSERT_EQ(cut.error, "");
    EXPECT_NEAR(cut.high.u - cut.low.u, 60.0, 1.0e-3);
    EXPECT_NEAR(Hatched(cut, -1.0, 61.0), 44.0 * 20.0, 15.0);
    EXPECT_NEAR(Hatched(cut, 11.0, 19.0), 0.0, 1.0) << "The first hole is open";
    EXPECT_NEAR(Hatched(cut, 41.0, 49.0), 0.0, 1.0) << "And so is the second one";
    EXPECT_NEAR(UprightAt(cut, 30.0), 0.0, 1.0e-3) << "The bend does not show";
    EXPECT_NEAR(UprightAt(cut, 11.0), 20.0, 1.0e-3);
    EXPECT_NEAR(UprightAt(cut, 60.0), 20.0, 1.0e-3);
}

TEST(DrawingBentSections, LookTheOtherWay) {
    Fixture f(Plate());
    const int id = AddView(f.drawing, f.sheet(), Section(f.first, {{-5.0, 10.0}, {30.0, 10.0}, {30.0, 30.0}, {65.0, 30.0}}, {0.0, 1.0}));
    const auto& cut = f.Of(id);
    ASSERT_EQ(cut.error, "");
    EXPECT_NEAR(Hatched(cut, -100.0, 100.0), 44.0 * 20.0, 15.0);
}

TEST(DrawingBentSections, LineOnASlantBelongsToTheCut) {
    Fixture f(Plate());
    const int id = AddView(f.drawing, f.sheet(), Section(f.first, {{-5.0, 10.0}, {20.0, 10.0}, {40.0, 30.0}, {65.0, 30.0}}, {0.0, -1.0}));
    const auto& cut = f.Of(id);
    ASSERT_EQ(cut.error, "");
    EXPECT_NEAR(Hatched(cut, -1.0, 61.0), 44.0 * 20.0, 20.0);
    EXPECT_NEAR(UprightAt(cut, 20.0) + UprightAt(cut, 40.0), 0.0, 1.0e-3);
}

TEST(DrawingBentSections, KeepsTheEdgeWhereOnlyOneSideHasMaterial) {
    // The step lies in the middle of a wide slot on one side of the line only.
    const auto slot = KernelAdapter::MakeBox(20.0, 25.0, 40.0, {30.0, 20.0, -10.0});
    const auto part = KernelAdapter::Boolean(KernelAdapter::MakeBox(60.0, 40.0, 20.0).value, slot.value, BooleanOp::Cut);
    ASSERT_TRUE(part.ok) << part.error;
    Fixture f(part.value);
    const int id = AddView(f.drawing, f.sheet(), Section(f.first, {{-5.0, 10.0}, {30.0, 10.0}, {30.0, 30.0}, {65.0, 30.0}}, {0.0, -1.0}));
    EXPECT_NEAR(UprightAt(f.Of(id), 30.0), 20.0, 1.0e-3);
}

TEST(DrawingBentSections, HalfSectionHasACenterLineInTheMiddle) {
    Fixture f(Tube());
    const int id = AddView(f.drawing, f.sheet(), Section(f.first, {{-25.0, 0.0}, {0.0, 0.0}, {0.0, -25.0}}, {0.0, -1.0}));
    const auto& cut = f.Of(id);
    ASSERT_EQ(cut.error, "");
    EXPECT_NEAR(Hatched(cut, -20.5, 0.0), 10.0 * 30.0, 8.0);
    EXPECT_NEAR(Hatched(cut, 0.0, 20.5), 0.0, 1.0e-6) << "This half shows the outside";
    EXPECT_NEAR(UprightAt(cut, 0.0), 0.0, 1.0e-3);
    EXPECT_NEAR(UprightAt(cut, -10.0), 30.0, 1.0e-3);
    EXPECT_NEAR(UprightAt(cut, 10.0), 0.0, 1.0e-3);
    const auto middle = std::count_if(cut.centerLines.begin(), cut.centerLines.end(), [](const CenterLine& line) { return !line.hidden && std::abs(line.from.u) < 1.0e-3 && std::abs(line.to.u) < 1.0e-3; });
    EXPECT_EQ(middle, 1);
}

TEST(DrawingBentSections, HalfSectionOpensTowardsTheViewer) {
    std::vector<Vec2> line{{-25.0, 0.0}, {0.0, 0.0}, {0.0, 25.0}};
    const Vec2 across = AcrossCut(line, {5.0, -80.0});
    EXPECT_NEAR(across.v, -1.0, 1.0e-12);
    OpenTowards(line, across);
    EXPECT_NEAR(line.back().v, -25.0, 1.0e-12);
    OpenTowards(line, across);
    EXPECT_NEAR(line.back().v, -25.0, 1.0e-12) << "It stays there";
}

TEST(DrawingBentSections, LineNeverComesBack) {
    EXPECT_TRUE(MayCutTo({{0, 0}}, {-10, 3}));
    EXPECT_TRUE(MayCutTo({{0, 0}, {10, 0}}, {10, 20}));
    EXPECT_TRUE(MayCutTo({{0, 0}, {10, 0}}, {20, 0}));
    EXPECT_FALSE(MayCutTo({{0, 0}, {10, 0}}, {5, 20}));
    EXPECT_FALSE(MayCutTo({{0, 0}, {10, 0}, {10, 10}}, {10, 2}));
}

TEST(DrawingBentSections, DimensionsOnlyHoldOnToWhatIsLeft) {
    Fixture f(Plate());
    const int id = AddView(f.drawing, f.sheet(), Section(f.first, {{-5.0, 10.0}, {30.0, 10.0}, {30.0, 30.0}, {65.0, 30.0}}, {0.0, -1.0}));
    // The front edges are cut away, the back ones are still there.
    const auto& edges = f.Of(id).edges;
    EXPECT_TRUE(std::any_of(edges.begin(), edges.end(), [](const SourceEdge& edge) { return edge.visible; }));
    const auto whole = f.model.Geometry(f.sheet(), Seen(StandardView::Front))->edges;
    const auto count = [](const auto& all) { return std::count_if(all.begin(), all.end(), [](const SourceEdge& edge) { return edge.visible || edge.hidden; }); };
    EXPECT_LT(count(edges), count(whole));
}

TEST(DrawingBentSections, CuttingLineIsDrawnWithItsBends) {
    Fixture f(Plate());
    const int id = AddView(f.drawing, f.sheet(), Section(f.first, {{-5.0, 10.0}, {30.0, 10.0}, {30.0, 30.0}, {65.0, 30.0}}, {0.0, -1.0}));
    const auto out = Compose(f.drawing, 0, f.model, {});
    const auto count = [&](Pen pen) { return std::count_if(out.strokes.begin(), out.strokes.end(), [&](const Stroke& s) { return s.owner == id && s.pen == pen && s.curve.points.front().v > 140.0; }); };
    EXPECT_EQ(count(Pen::Cut), 6) << "Two ends, and both sides of two bends";
    EXPECT_EQ(std::count_if(out.labels.begin(), out.labels.end(), [&](const Label& label) { return label.owner == id && label.text == "A"; }), 2);
}

TEST(DrawingDetails, CanHaveARectangle) {
    Fixture f(Plate());
    View detail;
    detail.kind = ViewKind::Detail;
    detail.parent = f.first;
    detail.scale = 2.0;
    detail.at = {250.0, 150.0};
    detail.detailCenter = {15.0, 10.0};
    detail.detailHalf = Vec2{12.0, 6.0};
    const int id = AddView(f.drawing, f.sheet(), detail);
    const auto& shown = f.Of(id);
    EXPECT_NEAR(shown.high.u - shown.low.u, 24.0, 1.0e-6);
    EXPECT_NEAR(shown.high.v - shown.low.v, 12.0, 1.0e-6);
    EXPECT_EQ(shown.marks.size(), 1U);

    const auto again = Parse(Serialize(f.drawing));
    ASSERT_TRUE(again.ok) << again.error;
    const auto half = FindView(again.value.sheets[0], id)->detailHalf;
    ASSERT_TRUE(half);
    EXPECT_DOUBLE_EQ(half->u, 12.0);
}

TEST(DrawingDraftViews, ShowWhatIsDrawnInThem) {
    const Model model(std::vector<ModelBody>{});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    View view;
    view.kind = ViewKind::Draft;
    view.scale = 0.5;
    view.at = {150.0, 100.0};
    const int id = AddView(drawing, sheet, view);
    const auto empty = model.Geometry(sheet, *FindView(sheet, id));
    EXPECT_EQ(empty->error, "");
    EXPECT_GT(empty->high.u - empty->low.u, 100.0) << "There is a place to draw in";

    const int lines = AddSketch(drawing, sheet, {0, id, SketchKind::Line, {{0.0, 0.0}, {40.0, 0.0}, {40.0, 30.0}}});
    AddSketch(drawing, sheet, {0, id, SketchKind::Circle, {{20.0, 10.0}, {25.0, 10.0}}});
    const auto drawn = model.Geometry(sheet, *FindView(sheet, id));
    ASSERT_EQ(drawn->edges.size(), 3U);
    EXPECT_NEAR(drawn->high.u - drawn->low.u, 40.0, 1.0e-6);
    EXPECT_NEAR(drawn->high.v - drawn->low.v, 30.0, 1.0e-6);

    // Dimensions measure at the scale of the view.
    const auto made = MakeDimension(*FindView(sheet, id), *drawn, {{kDraftBody, std::to_string(lines) + "/1", AnchorKind::Whole, {20.0, 0.0}}}, {20.0, -20.0});
    ASSERT_TRUE(made.ok) << made.error;
    AddDimension(drawing, sheet, made.value);
    const auto out = Compose(drawing, 0, model, {});
    EXPECT_TRUE(out.lost.empty());
    EXPECT_TRUE(std::any_of(out.labels.begin(), out.labels.end(), [](const Label& label) { return label.text.find("40") != std::string::npos; }));

    Remove(sheet, id);
    EXPECT_TRUE(sheet.sketches.empty());
    EXPECT_TRUE(sheet.dimensions.empty());
}

TEST(DrawingDraftViews, NeedNoFile) {
    Drawing drawing = NewDrawing();
    View view;
    view.kind = ViewKind::Draft;
    const int id = AddView(drawing, drawing.sheets[0], view);
    const auto model = Model::Of({});
    EXPECT_EQ(model->Geometry(drawing.sheets[0], *FindView(drawing.sheets[0], id))->error, "");
    const auto again = Parse(Serialize(drawing));
    ASSERT_TRUE(again.ok) << again.error;
    EXPECT_EQ(again.value.sheets[0].views[0].kind, ViewKind::Draft);
}

Model TwoBlocks() {
    Arrangement apart;
    apart.id = 4;
    apart.moved["lid"] = {0.0, 0.0, 30.0};
    return Model({Body("box", KernelAdapter::MakeBox(20.0, 20.0, 20.0).value), Body("lid", KernelAdapter::MakeBox(20.0, 20.0, 5.0, {0.0, 0.0, 20.0}).value)}, {}, {apart});
}

int CountOverlay(const ViewGeometry& geometry) {
    return static_cast<int>(std::count_if(geometry.curves.begin(), geometry.curves.end(), [](const DrawnCurve& c) { return c.line == LineClass::Overlay; }));
}

TEST(DrawingOverlays, ShowOnlyThePartsThatMove) {
    const Model model = TwoBlocks();
    const Sheet sheet;
    View view = Seen(StandardView::Front);
    EXPECT_EQ(CountOverlay(*model.Geometry(sheet, view)), 0);
    view.overlays.push_back({Overlay::Kind::Arrangement, 4});
    const auto with = model.Geometry(sheet, view);
    EXPECT_EQ(CountOverlay(*with), 4) << "The outline of the lid";
    EXPECT_NEAR(with->high.v, 55.0, 1.0e-3);
    EXPECT_EQ(with->overlayError, "");
    view.overlays[0].arrangement = 9;
    EXPECT_NE(model.Geometry(sheet, view)->overlayError, "");
}

TEST(DrawingOverlays, AskForTheOtherPositionOfAJoint) {
    Model model = TwoBlocks();
    const Sheet sheet;
    View view = Seen(StandardView::Front);
    view.overlays.push_back({Overlay::Kind::Slide, 0, "slider", 12.0});
    EXPECT_NE(model.Geometry(sheet, view)->overlayError, "") << "Nobody knows this joint";

    Model posed = TwoBlocks();
    int asked = 0;
    posed.SetPoser([&](const Overlay& overlay) {
        ++asked;
        EXPECT_EQ(overlay.target, "slider");
        std::vector<ModelBody> bodies{Body("box", KernelAdapter::MakeBox(20.0, 20.0, 20.0).value),
                                      Body("lid", KernelAdapter::MakeBox(20.0, 20.0, 5.0, {overlay.value, 0.0, 20.0}).value)};
        return spark3d::kernel::Result<std::vector<ModelBody>>::Success(std::move(bodies));
    });
    const auto with = posed.Geometry(sheet, view);
    EXPECT_EQ(with->overlayError, "");
    EXPECT_EQ(CountOverlay(*with), 4);
    EXPECT_NEAR(with->high.u, 32.0, 1.0e-3);
    static_cast<void>(posed.Geometry(sheet, view));
    EXPECT_EQ(asked, 1) << "It is kept";
}

TEST(DrawingOverlays, AreSaved) {
    Drawing drawing = NewDrawing();
    View view = Seen(StandardView::Front);
    view.overlays = {{Overlay::Kind::Turn, 0, "hinge", 45.0}, {Overlay::Kind::Arrangement, 2}};
    view.isFree = true;
    view.cutBends = {{1.0, 2.0}};
    view.centers = {false, true, true, true, 2.0, 9.0};
    AddView(drawing, drawing.sheets[0], view);
    const auto again = Parse(Serialize(drawing));
    ASSERT_TRUE(again.ok) << again.error;
    const auto& read = again.value.sheets[0].views[0];
    EXPECT_EQ(read.overlays, view.overlays);
    EXPECT_EQ(read.centers, view.centers);
    EXPECT_TRUE(read.isFree);
    ASSERT_EQ(read.cutBends.size(), 1U);
}

/// How many center lines the only view of a sheet draws.
int CountCenterStrokes(Fixture& f) {
    const auto out = Compose(f.drawing, 0, f.model, {});
    return static_cast<int>(std::count_if(out.strokes.begin(), out.strokes.end(), [&](const Stroke& s) { return s.owner == f.first && s.pen == Pen::Center; }));
}

TEST(DrawingAutoCenters, DrawTheCircleOfTheHoles) {
    std::vector<Vec2> holes;
    for (int i = 0; i < 6; ++i) {
        holes.push_back({14.0 * std::cos(i * std::numbers::pi / 3.0), 14.0 * std::sin(i * std::numbers::pi / 3.0)});
    }
    Fixture f(Drilled(Tube(), holes, 2.0));
    EXPECT_EQ(CountCenterStrokes(f), 2 * 7);
    const auto circles = HoleCirclesOf(f.Of(f.first).marks);
    ASSERT_EQ(circles.size(), 1U);
    EXPECT_NEAR(circles[0].radius, 14.0, 1.0e-6);
    EXPECT_EQ(circles[0].holes.size(), 6U);

    auto& options = FindView(f.sheet(), f.first)->centers;
    options.patterns = true;
    EXPECT_EQ(CountCenterStrokes(f), 2 + 1 + 2 + 6) << "The tube, the circle with its middle, and one line for each hole";
    options.patterns = false;
    options.largest = 5.0;
    EXPECT_EQ(CountCenterStrokes(f), 2 * 6) << "Without the tube";
    options.marks = false;
    EXPECT_EQ(CountCenterStrokes(f), 0);
}

TEST(DrawingAutoCenters, MarkRoundedCornersWhenAsked) {
    const auto box = KernelAdapter::MakeBox(60.0, 40.0, 20.0);
    std::vector<int> upright;
    const auto edges = KernelAdapter::EnumerateEdges(box.value);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const auto view = Model({Body("body", box.value)}).Geometry({}, Seen(StandardView::Top));
        if (!view->Find("body", "edge" + std::to_string(i))) {
            upright.push_back(static_cast<int>(i)); // It points at the viewer.
        }
    }
    ASSERT_EQ(upright.size(), 4U);
    const auto round = KernelAdapter::FilletEdges(box.value, upright, 5.0);
    ASSERT_TRUE(round.ok) << round.error;
    Fixture f(round.value);
    EXPECT_EQ(CountCenterStrokes(f), 0);
    FindView(f.sheet(), f.first)->centers.arcs = true;
    EXPECT_EQ(CountCenterStrokes(f), 2 * 4);
}

TEST(DrawingAlignment, FreeViewsLeaveTheirLine) {
    Fixture f(Plate());
    View side;
    side.kind = ViewKind::Projected;
    side.parent = f.first;
    side.scaleOfParent = true;
    side.direction = {1.0, 0.0};
    side.at = {200.0, 150.0};
    const int id = AddView(f.drawing, f.sheet(), side);
    MoveView(f.sheet(), id, {5.0, 7.0});
    EXPECT_DOUBLE_EQ(FindView(f.sheet(), id)->at.v, 150.0);
    FindView(f.sheet(), id)->isFree = true;
    MoveView(f.sheet(), id, {5.0, 7.0});
    UpdateDependents(f.drawing, f.sheet());
    EXPECT_DOUBLE_EQ(FindView(f.sheet(), id)->at.v, 157.0);
    FindView(f.sheet(), id)->isFree = false;
    UpdateDependents(f.drawing, f.sheet());
    EXPECT_DOUBLE_EQ(FindView(f.sheet(), id)->at.v, 150.0) << "Back in line";
}

} // namespace
