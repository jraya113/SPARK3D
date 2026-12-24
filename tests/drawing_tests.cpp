#include "spark3d/drawing/model_annotations.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing.hpp"
#include "spark3d/drawing/drawing_editor.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/drawing/view_geometry.hpp"
#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#ifdef SPARK3D_DWG_PROGRAM
#include "spark3d/process/dwg_converter.hpp"
#endif

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <sstream>
#include <thread>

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

/// 60 wide, 40 deep and 20 high, with a hole of diameter 16 from above at (20, 20).
Shape Plate(double width = 60.0) {
    const auto box = KernelAdapter::MakeBox(width, 40.0, 20.0);
    const auto drill = KernelAdapter::MakeCylinder(8.0, 40.0, {{20.0, 20.0, -10.0}, {0.0, 0.0, 1.0}});
    const auto plate = KernelAdapter::Boolean(box.value, drill.value, BooleanOp::Cut);
    EXPECT_TRUE(plate.ok) << plate.error;
    return plate.value;
}

View BaseView(StandardView side, double scale = 1.0) {
    View view;
    view.frame = FrameOf(side);
    view.pictorial = side == StandardView::Isometric;
    view.scale = scale;
    view.at = {100.0, 150.0};
    return view;
}

View Child(int parent, ViewKind kind, spark3d::kernel::Vec2 direction, double away = 80.0) {
    View view;
    view.kind = kind;
    view.parent = parent;
    view.scaleOfParent = true;
    view.direction = direction;
    view.at = {100.0 + away * direction.u, 150.0 + away * direction.v};
    return view;
}

int CountLines(const ViewGeometry& geometry, LineClass line) {
    return static_cast<int>(std::count_if(geometry.curves.begin(), geometry.curves.end(),
                                          [line](const DrawnCurve& curve) { return curve.line == line; }));
}

void ExpectSize(const ViewGeometry& geometry, double width, double height) {
    EXPECT_EQ(geometry.error, "");
    EXPECT_NEAR(geometry.high.u - geometry.low.u, width, 1.0e-3);
    EXPECT_NEAR(geometry.high.v - geometry.low.v, height, 1.0e-3);
}

void ExpectNear(const spark3d::kernel::Vec3& a, const spark3d::kernel::Vec3& b) {
    EXPECT_NEAR(a.x, b.x, 1.0e-9);
    EXPECT_NEAR(a.y, b.y, 1.0e-9);
    EXPECT_NEAR(a.z, b.z, 1.0e-9);
}

std::filesystem::path TempFile(const std::string& name) {
    const auto dir = std::filesystem::temp_directory_path() / "spark3d_drawing_tests";
    std::filesystem::create_directories(dir);
    return dir / name;
}

TEST(DrawingViews, MeshesAreLeftOut) {
    const auto mesh = spark3d::kernel::MakeMeshShape({{{0, 0, 0}, {900, 0, 0}, {0, 900, 0}, {0, 0, 900}},
                                                      {{{0, 2, 1}}, {{0, 1, 3}}, {{1, 2, 3}}, {{0, 3, 2}}}});
    ASSERT_TRUE(mesh.ok) << mesh.error;
    EXPECT_TRUE(Model({ModelBody{"mesh", mesh.value, {}}}).Empty());

    const Model model({ModelBody{"mesh", mesh.value, {}}, Body("plate", Plate())});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int front = AddView(drawing, sheet, BaseView(StandardView::Front));
    ExpectSize(*model.Geometry(sheet, *FindView(sheet, front)), 60.0, 20.0);
}

TEST(DrawingViews, ProjectedViewsFollowTheProjection) {
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int front = AddView(drawing, sheet, BaseView(StandardView::Front, 0.5));
    const int right = AddView(drawing, sheet, Child(front, ViewKind::Projected, {1.0, 0.0}));
    const int above = AddView(drawing, sheet, Child(front, ViewKind::Projected, {0.0, 1.0}));
    ExpectNear(TowardViewer(FindView(sheet, right)->frame), {1.0, 0.0, 0.0});
    ExpectNear(FindView(sheet, right)->frame.up, {0.0, 0.0, 1.0});
    ExpectNear(TowardViewer(FindView(sheet, above)->frame), {0.0, 0.0, 1.0});
    ExpectNear(FindView(sheet, above)->frame.right, {1.0, 0.0, 0.0});
    EXPECT_DOUBLE_EQ(FindView(sheet, right)->scale, 0.5);

    drawing.projection = Projection::FirstAngle;
    UpdateDependents(drawing, sheet);
    ExpectNear(TowardViewer(FindView(sheet, right)->frame), {-1.0, 0.0, 0.0});
    ExpectNear(FindView(sheet, right)->frame.up, {0.0, 0.0, 1.0});
    ExpectNear(TowardViewer(FindView(sheet, above)->frame), {0.0, 0.0, -1.0});
    ExpectNear(FindView(sheet, above)->frame.right, {1.0, 0.0, 0.0});
}

TEST(DrawingViews, ShowVisibleAndHiddenEdges) {
    const Model model({Body("body", Plate())});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int front = AddView(drawing, sheet, BaseView(StandardView::Front));
    const int top = AddView(drawing, sheet, BaseView(StandardView::Top));
    const auto& side = *model.Geometry(sheet, *FindView(sheet, front));
    ExpectSize(side, 60.0, 20.0);
    EXPECT_GE(CountLines(side, LineClass::Hidden), 2); // The sides of the hole
    ASSERT_EQ(side.centerLines.size(), 1U);
    EXPECT_TRUE(side.centerLines[0].hidden);
    EXPECT_NEAR(side.centerLines[0].from.u, 20.0, 1.0e-6);

    const auto& above = *model.Geometry(sheet, *FindView(sheet, top));
    ExpectSize(above, 60.0, 40.0);
    ASSERT_EQ(above.marks.size(), 1U);
    EXPECT_NEAR(above.marks[0].at.u, 20.0, 1.0e-6);
    EXPECT_NEAR(above.marks[0].at.v, 20.0, 1.0e-6);
    EXPECT_NEAR(above.marks[0].radius, 8.0, 1.0e-6);
    const bool hasCircle = std::any_of(above.curves.begin(), above.curves.end(), [](const DrawnCurve& c) {
        return c.line == LineClass::Visible && c.curve.kind == Curve::Kind::Arc && std::abs(c.curve.radius - 8.0) < 1.0e-6;
    });
    EXPECT_TRUE(hasCircle);
}

TEST(DrawingViews, SectionCutsTheModelAndHatchesTheMaterial) {
    const Model model({Body("body", Plate())});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int top = AddView(drawing, sheet, BaseView(StandardView::Top));
    View section = Child(top, ViewKind::Section, {0.0, -1.0});
    section.cutFrom = {-5.0, 20.0};
    section.cutTo = {65.0, 20.0};
    const int id = AddView(drawing, sheet, section);
    EXPECT_EQ(FindView(sheet, id)->name, "A");
    const auto& cut = *model.Geometry(sheet, *FindView(sheet, id));
    ExpectSize(cut, 60.0, 20.0);
    ASSERT_FALSE(cut.cuts.empty());

    // 44 of the 60 mm are material, so the lines at 45 degrees have a known total length.
    double length = 0.0;
    constexpr double kSpacing = 0.5;
    for (const auto& face : cut.cuts) {
        for (const auto& [from, to] : Hatch(cut, face, kSpacing)) {
            length += std::hypot(to.u - from.u, to.v - from.v);
            const double middle = 0.5 * (from.u + to.u);
            EXPECT_FALSE(middle > 12.0 && middle < 28.0) << "Hatching in the hole";
        }
    }
    EXPECT_NEAR(length * kSpacing, 44.0 * 20.0, 15.0);
    EXPECT_EQ(CountLines(cut, LineClass::Hidden), 0) << "The hole is open now";
}

TEST(DrawingViews, SectionBesideTheModelSaysSo) {
    const Model model({Body("body", Plate())});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int top = AddView(drawing, sheet, BaseView(StandardView::Top));
    View section = Child(top, ViewKind::Section, {0.0, -1.0});
    section.cutFrom = {-5.0, 500.0};
    section.cutTo = {65.0, 500.0};
    const int id = AddView(drawing, sheet, section);
    const auto& beside = *model.Geometry(sheet, *FindView(sheet, id));
    EXPECT_TRUE(!beside.error.empty() || beside.cuts.empty());
}

TEST(DrawingViews, NewViewsFindAFreePlace) {
    const Model model({Body("body", Plate())});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const View view = BaseView(StandardView::Top);
    const Vec2 middle = FreeCenter(sheet);
    const Vec2 first = FreeCenter(sheet, model, view);
    EXPECT_NEAR(std::hypot(first.u - middle.u, first.v - middle.v), 0.0, 1.0e-9);
    PlaceView(drawing, sheet, model, view, first);
    const Vec2 second = FreeCenter(sheet, model, view);
    const auto geometry = model.Geometry(sheet, view);
    EXPECT_TRUE(std::abs(second.u - first.u) > (geometry->high.u - geometry->low.u) * view.scale ||
                std::abs(second.v - first.v) > (geometry->high.v - geometry->low.v) * view.scale);
    View huge = view;
    huge.scale = 50.0;
    EXPECT_NEAR(std::hypot(FreeCenter(sheet, model, huge).u - middle.u, FreeCenter(sheet, model, huge).v - middle.v), 0.0, 1.0e-9) << "nothing is free";
}

TEST(DrawingViews, NewViewsAndTablesStayOffWhatIsThere) {
    const Model model({Body("body", Plate())});
    DocumentInfo info;
    for (int i = 0; i < 12; ++i) {
        info.parts.push_back({{"body"}, "", "Part " + std::to_string(i), "Steel"});
    }
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const auto isClear = [&](const Vec2& low, const Vec2& high, int own) {
        const auto taken = TakenAreas(drawing, 0, model, info);
        return std::none_of(taken.begin(), taken.end(), [&](const Area& other) {
            return other.owner != own && low.u < other.high.u && other.low.u < high.u && low.v < other.high.v && other.low.v < high.v;
        });
    };
    // A note stands where the next view would go.
    const View view = BaseView(StandardView::Top);
    const Vec2 middle = FreeCenter(sheet, model, view);
    Note note;
    note.text = "Break all sharp edges";
    note.at = middle;
    AddNote(drawing, sheet, note);
    const Vec2 at = FreeCenter(sheet, model, view, TakenAreas(drawing, 0, model, info));
    const int first = PlaceView(drawing, sheet, model, view, at);
    const auto geometry = model.Geometry(sheet, *FindView(sheet, first));
    EXPECT_TRUE(isClear(ToSheet(*FindView(sheet, first), geometry->low), ToSheet(*FindView(sheet, first), geometry->high), first));

    // A view lies where the parts list goes.
    const Vec2 usual = TablePlace(sheet, TableKind::Parts);
    const int second = PlaceView(drawing, sheet, model, view, {usual.u - 30.0, usual.v + 30.0});
    const int list = AddTable(drawing, sheet, {0, TableKind::Parts, usual, 0, {}, {}});
    const auto areaOf = [&](int id) {
        const auto taken = TakenAreas(drawing, 0, model, info);
        return *std::find_if(taken.begin(), taken.end(), [&](const Area& area) { return area.owner == id; });
    };
    EXPECT_FALSE(isClear(areaOf(list).low, areaOf(list).high, list));
    MoveToFreePlace(drawing, 0, list, model, info);
    EXPECT_TRUE(isClear(areaOf(list).low, areaOf(list).high, list));
    const auto [blockLow, blockHigh] = TitleBlockArea(sheet);
    EXPECT_FALSE(areaOf(list).high.u > blockLow.u + 1.0e-3 && areaOf(list).low.v < blockHigh.v - 1.0e-3) << "on the title block";

    // On an empty sheet it goes to its usual place.
    std::erase_if(sheet.views, [&](const View& each) { return each.id == second; });
    sheet.tables.clear();
    const int again = AddTable(drawing, sheet, {0, TableKind::Parts, usual, 0, {}, {}});
    MoveToFreePlace(drawing, 0, again, model, info);
    EXPECT_NEAR(FindTable(sheet, again)->at.v, usual.v, 1.0e-9);
}

TEST(DrawingViews, TheScaleCountsAllViews) {
    const Model model({Body("body", Plate())});
    const auto place = [&](Sheet& sheet, Drawing& drawing, double scale) {
        View view = BaseView(StandardView::Top);
        view.scale = scale;
        const int first = PlaceView(drawing, sheet, model, view, {100.0, 180.0});
        return std::vector<int>{first, PlaceView(drawing, sheet, model, view, {180.0, 180.0})};
    };
    const double scale = ScaleWithRoom(5.0, [&](double smaller) {
        Drawing trial = NewDrawing();
        const auto views = place(trial.sheets[0], trial, smaller);
        return HaveRoom(trial.sheets[0], model, views, {});
    });
    EXPECT_DOUBLE_EQ(scale, 1.0) << "60 mm wide and 80 mm apart";
    EXPECT_DOUBLE_EQ(ScaleWithRoom(5.0, [](double) { return false; }), 5.0);
    Drawing one = NewDrawing();
    const auto views = place(one.sheets[0], one, 1.0);
    EXPECT_FALSE(HaveRoom(one.sheets[0], model, views, {{99, {90.0, 170.0}, {95.0, 175.0}}})) << "something is there";
}

TEST(DrawingViews, PartsAreDrawnApart) {
    const auto low = KernelAdapter::MakeBox(10.0, 10.0, 10.0);
    const auto high = KernelAdapter::MakeBox(10.0, 10.0, 10.0, {0.0, 0.0, 10.0});
    Arrangement apart;
    apart.id = 3;
    apart.moved = {{"high", {0.0, 0.0, 20.0}}, {"gone", {5.0, 0.0, 0.0}}};
    Arrangement alone;
    alone.id = 4;
    alone.hidden = {"low"};
    const Model model({Body("low", low.value), Body("high", high.value)}, {}, {apart, alone});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];

    const auto show = [&](int arrangement) {
        View view = BaseView(StandardView::Front);
        view.arrangement = arrangement;
        return AddView(drawing, sheet, view);
    };
    const int together = show(0);
    ExpectSize(*model.Geometry(sheet, *FindView(sheet, together)), 10.0, 20.0);
    const int exploded = show(3);
    const auto geometry = model.Geometry(sheet, *FindView(sheet, exploded));
    ExpectSize(*geometry, 10.0, 40.0);
    EXPECT_NE(geometry->Find("high", "edge0"), nullptr);
    // The line runs from where the part belongs up to the part, which covers the rest.
    ASSERT_EQ(CountLines(*geometry, LineClass::Trail), 1);
    const auto trail = std::find_if(geometry->curves.begin(), geometry->curves.end(), [](const DrawnCurve& c) { return c.line == LineClass::Trail; });
    EXPECT_NEAR(trail->curve.points.front().v, 15.0, 0.01);
    EXPECT_NEAR(trail->curve.points.back().v, 30.0, 0.01);
    // The colors follow the parts.
    const auto apartColors = model.Shading(sheet, *FindView(sheet, exploded));
    const auto togetherColors = model.Shading(sheet, *FindView(sheet, together));
    ASSERT_TRUE(apartColors && togetherColors);
    EXPECT_NEAR(static_cast<double>(apartColors->height) / togetherColors->height, 2.0, 0.1);
    ExpectSize(*model.Geometry(sheet, *FindView(sheet, show(4))), 10.0, 10.0);

    // A view made from it shows the parts apart as well, and from above the line is a point.
    const int side = AddView(drawing, sheet, Child(exploded, ViewKind::Projected, {1.0, 0.0}));
    ExpectSize(*model.Geometry(sheet, *FindView(sheet, side)), 10.0, 40.0);
    const int above = AddView(drawing, sheet, Child(exploded, ViewKind::Projected, {0.0, 1.0}));
    EXPECT_EQ(CountLines(*model.Geometry(sheet, *FindView(sheet, above)), LineClass::Trail), 0);

    EXPECT_FALSE(model.Geometry(sheet, *FindView(sheet, show(9)))->error.empty());

    const auto read = Parse(Serialize(drawing));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(FindView(read.value.sheets[0], exploded)->arrangement, 3);
}

TEST(DrawingViews, DetailShowsOnlyTheCircle) {
    const Model model({Body("body", Plate())});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int top = AddView(drawing, sheet, BaseView(StandardView::Top));
    View detail;
    detail.kind = ViewKind::Detail;
    detail.parent = top;
    detail.scale = 2.0;
    detail.detailCenter = {60.0, 40.0};
    detail.detailRadius = 10.0;
    const int id = AddView(drawing, sheet, detail);
    const auto& corner = *model.Geometry(sheet, *FindView(sheet, id));
    ASSERT_EQ(CountLines(corner, LineClass::Visible), 2);
    for (const auto& drawn : corner.curves) {
        for (const auto& p : drawn.curve.points) {
            EXPECT_LE(std::hypot(p.u - 60.0, p.v - 40.0), 10.0 + 1.0e-6);
        }
    }
}

TEST(DrawingViews, RemovingAViewTakesItsDependentsAlong) {
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int front = AddView(drawing, sheet, BaseView(StandardView::Front));
    const int right = AddView(drawing, sheet, Child(front, ViewKind::Projected, {1.0, 0.0}));
    const int other = AddView(drawing, sheet, BaseView(StandardView::Top));
    Dimension dimension;
    dimension.view = right;
    AddDimension(drawing, sheet, dimension);
    Note note;
    note.view = right;
    AddNote(drawing, sheet, note);
    AddNote(drawing, sheet, {});
    Remove(sheet, front);
    ASSERT_EQ(sheet.views.size(), 1U);
    EXPECT_EQ(sheet.views[0].id, other);
    EXPECT_TRUE(sheet.dimensions.empty());
    EXPECT_EQ(sheet.notes.size(), 1U);
}

TEST(DrawingViews, ProjectedViewsStayInLine) {
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int front = AddView(drawing, sheet, BaseView(StandardView::Front));
    const int right = AddView(drawing, sheet, Child(front, ViewKind::Projected, {1.0, 0.0}));
    MoveView(sheet, right, {10.0, 25.0});
    EXPECT_DOUBLE_EQ(FindView(sheet, right)->at.u, 190.0);
    EXPECT_DOUBLE_EQ(FindView(sheet, right)->at.v, 150.0);
    MoveView(sheet, front, {-5.0, 5.0});
    EXPECT_DOUBLE_EQ(FindView(sheet, right)->at.u, 185.0);
    EXPECT_DOUBLE_EQ(FindView(sheet, right)->at.v, 155.0);
}

class DrawingDimensions : public testing::Test {
protected:
    DrawingDimensions()
        : drawing(NewDrawing()),
          top(AddView(drawing, drawing.sheets[0], BaseView(StandardView::Top))) {}

    [[nodiscard]] const View& TheView() const { return *FindView(drawing.sheets[0], top); }
    [[nodiscard]] std::shared_ptr<const ViewGeometry> Geometry(const Model& model) const {
        return model.Geometry(drawing.sheets[0], TheView());
    }
    [[nodiscard]] Dimension Make(const Model& model, const std::vector<spark3d::kernel::Vec2>& clicks,
                                 spark3d::kernel::Vec2 text) const {
        const auto geometry = Geometry(model);
        std::vector<Anchor> picked;
        for (const auto& click : clicks) {
            const auto anchor = PickAnchor(*geometry, click, 1.0, false);
            EXPECT_TRUE(anchor.has_value());
            picked.push_back(anchor.value_or(Anchor{}));
        }
        auto made = MakeDimension(TheView(), *geometry, picked, text);
        EXPECT_TRUE(made.ok) << made.error;
        RememberPlaces(*geometry, made.value.anchors);
        return made.value;
    }

    Drawing drawing;
    int top;
};

TEST_F(DrawingDimensions, MeasureLinesCirclesAndDistances) {
    const Model model({Body("body", Plate())});
    const auto geometry = Geometry(model);
    const Dimension width = Make(model, {{30.0, 0.2}}, {30.0, -10.0});
    EXPECT_EQ(width.kind, DimensionKind::Horizontal);
    EXPECT_NEAR(Measure(*geometry, width).value_or(0.0), 60.0, 1.0e-6);
    const Dimension hole = Make(model, {{28.0, 20.0}}, {40.0, 30.0});
    EXPECT_EQ(hole.kind, DimensionKind::Diameter);
    EXPECT_EQ(DimensionText(hole, *Measure(*geometry, hole)), "\u00d816");
    const Dimension place = Make(model, {{0.0, 30.0}, {20.0, 20.0}}, {10.0, 50.0});
    EXPECT_NEAR(Measure(*geometry, place).value_or(0.0), 20.0, 1.0e-6);
    const Dimension angle = Make(model, {{0.2, 30.0}, {30.0, 0.2}}, {10.0, 10.0});
    EXPECT_EQ(angle.kind, DimensionKind::Angle);
    EXPECT_NEAR(Measure(*geometry, angle).value_or(0.0), 90.0, 1.0e-6);
}

TEST_F(DrawingDimensions, FollowTheModel) {
    const Model before({Body("body", Plate())});
    const Dimension width = Make(before, {{30.0, 0.2}}, {30.0, -10.0});
    const Model after({Body("body", Plate(75.0))});
    EXPECT_NEAR(Measure(*Geometry(after), width).value_or(0.0), 75.0, 1.0e-6);

    const Model gone({Body("other", Plate())});
    EXPECT_FALSE(Measure(*Geometry(gone), width).has_value());
    const int id = AddDimension(drawing, drawing.sheets[0], width);
    const auto graphics = Compose(drawing, 0, gone, {});
    EXPECT_EQ(graphics.lost, std::vector<int>{id});
}

TEST_F(DrawingDimensions, WriteTolerances) {
    Dimension d;
    d.prefix = "\u00d8";
    EXPECT_EQ(DimensionText(d, 20.0), "\u00d820");
    d.tolerance = ToleranceKind::Symmetric;
    d.upper = 0.1;
    EXPECT_EQ(DimensionText(d, 20.0), "\u00d820 \u00b10.1");
    d.tolerance = ToleranceKind::Deviation;
    d.lower = -0.05;
    EXPECT_EQ(DimensionText(d, 20.0), "\u00d820 +0.10/-0.05") << "Both have the same number of digits";
    d.tolerance = ToleranceKind::Limits;
    EXPECT_EQ(DimensionText(d, 20.0), "\u00d819.95-20.10") << "On one line, the smaller one comes first";
    d.lower = 0.0;
    d.tolerance = ToleranceKind::Deviation;
    EXPECT_EQ(DimensionText(d, 20.0), "\u00d820 +0.1/0");
    d.upper = 0.005;
    d.decimals = 2;
    EXPECT_EQ(DimensionText(d, 20.0), "\u00d820 +0.005/0") << "Rounding it would change the part";
    EXPECT_EQ(NumberText(-0.0001, 2), "0");
}

TEST(DimensionTextIso, KeepsItsOwnRules) {
    Dimension d;
    d.standard = DimensionStandard::Iso;
    d.prefix = "\u00d8";
    d.tolerance = ToleranceKind::Deviation;
    d.upper = 0.1;
    d.lower = -0.05;
    EXPECT_EQ(DimensionText(d, 20.0), "\u00d820 +0.1/-0.05");
    d.tolerance = ToleranceKind::Limits;
    EXPECT_EQ(DimensionText(d, 20.0), "\u00d820.1/19.95");
    d.tolerance = ToleranceKind::None;
    d.unit = 25.4;
    EXPECT_EQ(DimensionText(d, 12.7), "\u00d80.5");
    d.unit = 1.0;
    d.fit = "H7";
    d.tolerance = ToleranceKind::Deviation;
    d.upper = 0.021;
    d.lower = 0.0;
    EXPECT_EQ(DimensionText(d, 20.0), "\u00d820 H7 +0.021/0");
}

TEST(DimensionTextAsme, InchesHaveNoLeadingZeroAndKeepTheLastOnes) {
    Dimension d;
    d.unit = 25.4;
    d.decimals = 2; // An inch gets one more.
    EXPECT_EQ(DimensionText(d, 12.7), ".500");
    EXPECT_EQ(DimensionText(d, 38.1), "1.500");
    d.tolerance = ToleranceKind::Symmetric;
    d.upper = 0.005 * 25.4;
    EXPECT_EQ(DimensionText(d, 12.7), ".500 \u00b1.005");
    d.tolerance = ToleranceKind::Deviation;
    d.lower = 0.0;
    EXPECT_EQ(DimensionText(d, 12.7), ".500 +.005/-.000") << "The zero has all digits and the other sign";
    d.upper = 0.0;
    d.lower = -0.0005 * 25.4;
    EXPECT_EQ(DimensionText(d, 12.7), ".5000 +.0000/-.0005") << "The size has as many digits as its tolerance";
    d.tolerance = ToleranceKind::Limits;
    d.upper = 0.002 * 25.4;
    d.lower = -0.002 * 25.4;
    EXPECT_EQ(DimensionText(d, 12.7), ".498-.502");
}

TEST(DimensionTextAsme, MillimetersHaveALeadingZeroAndNoLastOnes) {
    Dimension d;
    EXPECT_EQ(DimensionText(d, 0.5), "0.5");
    EXPECT_EQ(DimensionText(d, 12.0), "12");
    d.tolerance = ToleranceKind::Symmetric;
    d.upper = 0.15;
    EXPECT_EQ(DimensionText(d, 12.0), "12 \u00b10.15");
    d.tolerance = ToleranceKind::Limits;
    d.upper = 0.5;
    d.lower = 0.0;
    EXPECT_EQ(DimensionText(d, 12.0), "12.0-12.5");
    // A fit says its limits for information.
    d.fit = "H7";
    d.tolerance = ToleranceKind::Deviation;
    d.upper = 0.021;
    EXPECT_EQ(DimensionText(d, 20.0), "20 H7 (20.000-20.021)");
    const auto texts = TextsOf(d, 20.0);
    EXPECT_EQ(texts.upper, "20.021") << "The larger one is above";
    EXPECT_EQ(texts.lower, "20.000");
}

TEST(DimensionTexts, AWordDoesNotRunIntoTheNumber) {
    Dimension d;
    d.kind = DimensionKind::Aligned;
    d.unit = 25.4;
    d.decimals = 2;
    const auto text = [&d]() { return DimensionText(d, 76.2); };
    d.prefix = "Width";
    EXPECT_EQ(text(), "Width 3.000");
    d.prefix = "Width ";
    EXPECT_EQ(text(), "Width 3.000");
    d.prefix = "SR";
    EXPECT_EQ(text(), "SR3.000");
    d.prefix = "";
    d.suffix = "TYP";
    EXPECT_EQ(text(), "3.000 TYP");
    d.suffix = "mm";
    EXPECT_EQ(text(), "3.000mm");
}

TEST(ModelAnnotations, TextsAreReadableFromEverySide) {
    const Frame frame{{1, 0, 0}, {0, 1, 0}}; // On the XY plane, seen from above
    const auto expectFrame = [](const Frame& is, const Vec3& right, const Vec3& up) {
        EXPECT_NEAR(is.right.x, right.x, 1e-9);
        EXPECT_NEAR(is.right.y, right.y, 1e-9);
        EXPECT_NEAR(is.up.x, up.x, 1e-9);
        EXPECT_NEAR(is.up.y, up.y, 1e-9);
    };
    expectFrame(ReadableFrame(frame, {0, 0, 1}, {0, 1, 0}, frame), {1, 0, 0}, {0, 1, 0});
    expectFrame(ReadableFrame(frame, {0, 0, -1}, {0, 1, 0}, frame), {-1, 0, 0}, {0, 1, 0});
    expectFrame(ReadableFrame(frame, {0, 0, 1}, {0, -1, 0}, frame), {-1, 0, 0}, {0, -1, 0});
    expectFrame(ReadableFrame(frame, {0, 0, -1}, {0, -1, 0}, frame), {1, 0, 0}, {0, -1, 0});
    // From the edge, a text stays as it was.
    const Frame behind{{-1, 0, 0}, {0, 1, 0}};
    expectFrame(ReadableFrame(frame, {0, -1, 0.01}, {0, 0, 1}, frame), {1, 0, 0}, {0, 1, 0});
    expectFrame(ReadableFrame(frame, {0, 1, -0.01}, {0, 0, 1}, behind), {-1, 0, 0}, {0, 1, 0});
    // Whatever the direction, it is seen from its front and does not read to the left.
    for (int i = 0; i < 24; ++i) {
        for (const double height : {-1.0, -0.3, 0.3, 1.0}) {
            const double turn = i * 0.2617993877991494;
            const auto now = ReadableFrame(frame, {std::cos(turn), std::sin(turn), height}, {0, 0, 1}, frame);
            EXPECT_GT(TowardViewer(now).z * height, 0.0);
        }
    }
}

TEST(DimensionTextAsme, TypedTolerancesAreShownInFull) {
    Dimension d;
    d.kind = DimensionKind::Horizontal;
    d.tolerance = ToleranceKind::Symmetric;
    d.upper = 0.254;
    EXPECT_EQ(DimensionText(d, 85.0), "85 \u00b10.254");
    d.unit = 25.4;
    d.upper = 0.25; // .00984..., which has no end
    EXPECT_EQ(DimensionText(d, 25.4), "1.000 \u00b1.010");
}

TEST(DimensionTextAsme, AnglesHaveAsManyDigitsAsTheirTolerance) {
    Dimension d;
    d.kind = DimensionKind::Angle;
    d.suffix = "\u00b0";
    d.unit = 25.4; // Means nothing for an angle
    EXPECT_EQ(DimensionText(d, 45.0), "45\u00b0");
    d.tolerance = ToleranceKind::Symmetric;
    d.upper = 0.5;
    EXPECT_EQ(DimensionText(d, 45.0), "45.0\u00b0 \u00b10.5\u00b0");
}

TEST(DimensionTextAsme, CountsAndReferencesAndTolerancesInFrames) {
    Dimension d;
    d.prefix = "4x \u00d8";
    EXPECT_EQ(DimensionText(d, 6.0), "4X \u00d86");
    d.reference = true;
    d.tolerance = ToleranceKind::Symmetric;
    d.upper = 0.1;
    EXPECT_EQ(DimensionText(d, 6.0), "(4X \u00d86)");
    EXPECT_EQ(ToleranceNumber("0.010(M)", 25.4, DimensionStandard::Asme), ".010(M)");
    EXPECT_EQ(ToleranceNumber("0.010(U)0.002", 25.4, DimensionStandard::Asme), ".010(U).002");
    EXPECT_EQ(ToleranceNumber(".20(M)", 1.0, DimensionStandard::Asme), "0.2(M)");
    EXPECT_EQ(ToleranceNumber("0.20", 1.0, DimensionStandard::Iso), "0.20");
}

TEST(DrawingLetters, GoOnWithTwoLetters) {
    EXPECT_EQ(LetterAt(0), "A");
    EXPECT_EQ(LetterAt(8), "J") << "I looks like a digit";
    EXPECT_EQ(LetterAt(22), "Z");
    EXPECT_EQ(LetterAt(23), "AA") << "A1 is the name of a datum target";
    EXPECT_EQ(LetterAt(24), "AB");
    EXPECT_EQ(LetterAt(19, false), "Y");
    EXPECT_EQ(LetterAt(20, false), "AA");
}

/// Whether a stroke of a dimension goes through a text of it.
bool CrossesText(const SheetGraphics& graphics, int owner) {
    for (const auto& label : graphics.labels) {
        const double width = TextWidth(label.text, label.height);
        for (const auto& stroke : graphics.strokes) {
            if (label.owner != owner || stroke.owner != owner) {
                continue;
            }
            const auto& points = stroke.curve.points;
            for (std::size_t p = 0; p + 1 < points.size(); ++p) {
                for (int i = 0; i <= 200; ++i) {
                    const double u = points[p].u + (points[p + 1].u - points[p].u) * i / 200.0;
                    const double v = points[p].v + (points[p + 1].v - points[p].v) * i / 200.0;
                    if (u > label.at.u && u < label.at.u + width && v > label.at.v && v < label.at.v + label.height) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

TEST_F(DrawingDimensions, AsmeTextIsLevelInABrokenLine) {
    const Model model({Body("body", Plate())});
    auto& sheet = drawing.sheets[0];
    std::vector<int> ids;
    for (const spark3d::kernel::Vec2 text : {spark3d::kernel::Vec2{30.0, -15.0}, {58.0, -25.0}, {75.0, -35.0}, {-20.0, -45.0}}) {
        ids.push_back(AddDimension(drawing, sheet, Make(model, {{30.0, 0.2}}, text)));
    }
    ids.push_back(AddDimension(drawing, sheet, Make(model, {{0.2, 30.0}}, {-20.0, 20.0})));   // Upright
    ids.push_back(AddDimension(drawing, sheet, Make(model, {{28.0, 20.0}}, {40.0, 30.0})));   // Outside of the circle
    ids.push_back(AddDimension(drawing, sheet, Make(model, {{28.0, 20.0}}, {22.0, 21.0})));   // Inside
    ids.push_back(AddDimension(drawing, sheet, Make(model, {{0.2, 30.0}, {30.0, 0.2}}, {10.0, 10.0})));
    for (const auto tolerance : {ToleranceKind::None, ToleranceKind::Symmetric, ToleranceKind::Limits}) {
        for (auto& d : sheet.dimensions) {
            d.tolerance = tolerance;
            d.upper = 0.1;
            d.lower = -0.1;
        }
        const auto graphics = Compose(drawing, 0, model, {});
        EXPECT_TRUE(graphics.lost.empty());
        for (const int id : ids) {
            EXPECT_FALSE(CrossesText(graphics, id)) << id - ids[0];
            for (const auto& label : graphics.labels) {
                if (label.owner == id) {
                    EXPECT_EQ(label.angle, 0.0);
                    EXPECT_EQ(label.height, kTextHeight) << "A tolerance is as high as its size";
                }
            }
            EXPECT_EQ(std::count_if(graphics.fills.begin(), graphics.fills.end(), [&](const Fill& f) { return f.owner == id; }), id == ids[5] || id == ids[6] ? 1 : 2) << "The number is too wide for the inside of the hole";
        }
    }
    drawing.standard = DimensionStandard::Iso; // Beside the line
    const auto iso = Compose(drawing, 0, model, {});
    EXPECT_TRUE(std::any_of(iso.labels.begin(), iso.labels.end(), [&](const Label& l) { return l.owner == ids[4] && l.angle > 1.5; }));
}

TEST(DrawingStandard, IsKeptAndNamedOnTheSheet) {
    Drawing drawing = NewDrawing();
    EXPECT_EQ(drawing.standard, DimensionStandard::Asme);
    const auto says = [&](const std::string& text, const DocumentInfo& info) {
        const auto graphics = Compose(drawing, 0, Model({}), info);
        return std::any_of(graphics.labels.begin(), graphics.labels.end(), [&](const Label& l) { return l.text.find(text) != std::string::npos; });
    };
    DocumentInfo info;
    EXPECT_TRUE(says("ASME Y14.5-2018", info));
    EXPECT_TRUE(says("DIMENSIONS ARE IN MILLIMETERS", info));
    EXPECT_FALSE(says("TOLERANCES:", info)) << "Nobody said any";
    info.unit = 25.4;
    info.tolerances = ".XX \u00b1.01; .XXX \u00b1.005";
    EXPECT_TRUE(says("DIMENSIONS ARE IN INCHES", info));
    EXPECT_TRUE(says(".XXX \u00b1.005", info));
    drawing.titleBlock.tolerances = "ANGLES \u00b11\u00b0";
    EXPECT_FALSE(says(".XXX \u00b1.005", info));
    EXPECT_TRUE(says("ANGLES \u00b11\u00b0", info));

    const auto read = Parse(Serialize(drawing));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.value.standard, DimensionStandard::Asme);
    EXPECT_EQ(read.value.titleBlock.tolerances, drawing.titleBlock.tolerances);
    drawing.standard = DimensionStandard::Iso;
    EXPECT_EQ(Parse(Serialize(drawing)).value.standard, DimensionStandard::Iso);
    EXPECT_FALSE(says("ASME", info));
    // A drawing from before there was a choice keeps its look.
    std::string text = Serialize(drawing);
    const std::string own = "\"standard\":\"iso\",";
    ASSERT_NE(text.find(own), std::string::npos);
    text.erase(text.find(own), own.size());
    EXPECT_EQ(Parse(text).value.standard, DimensionStandard::Iso);
}

TEST(DrawingTitleBlock, TakesThePropertiesOfTheModel) {
    Drawing drawing = NewDrawing();
    DocumentInfo info;
    info.title = "Part1";
    info.properties = {{"TITLE", "Base plate"}, {"PART NUMBER", "A-100"}, {"DESIGNER", "Workshop"}, {"REVISION", "C"}};
    const auto says = [&](const std::string& text) {
        const auto graphics = Compose(drawing, 0, Model({}), info);
        return std::any_of(graphics.labels.begin(), graphics.labels.end(), [&](const Label& l) { return l.text.find(text) != std::string::npos; });
    };
    for (const auto& [name, text] : info.properties) {
        EXPECT_TRUE(says(text)) << name;
    }
    EXPECT_FALSE(says("Part1"));
    drawing.titleBlock.title = "Special plate";
    EXPECT_TRUE(says("Special plate")) << "the drawing can say something else";
    EXPECT_FALSE(says("Base plate"));
    info.properties.clear();
    EXPECT_TRUE(says("Part1"));
}

TEST(DrawingFrames, HaveRowsModifiersAndCircles) {
    const Model model({Body("body", Plate())});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int top = AddView(drawing, sheet, BaseView(StandardView::Top));
    GeometricTolerance frame{Characteristic::Position, true, "0.5(M)", {"A", "B(M)", "C"}};
    const auto count = [&]() {
        const auto graphics = Compose(drawing, 0, model, {});
        const int id = sheet.symbols.back().id;
        const auto arcs = std::count_if(graphics.strokes.begin(), graphics.strokes.end(), [&](const Stroke& s) { return s.owner == id && s.curve.kind == Curve::Kind::Arc; });
        const auto labels = std::count_if(graphics.labels.begin(), graphics.labels.end(), [&](const Label& l) { return l.owner == id; });
        return std::pair{arcs, labels};
    };
    AddSymbol(drawing, sheet, {0, top, {10.0, 10.0}, {200.0, 200.0}, frame});
    const auto plain = count();
    EXPECT_EQ(plain.first, 3); // Of the position sign and the two letters
    EXPECT_EQ(plain.second, 6); // Ø0.5, M, A, B, M and C
    frame.more = {{std::nullopt, true, "0.1(M)", {"A"}}, {Characteristic::Perpendicularity, true, "0.05", {"A"}}};
    frame.reach = ToleranceReach::AllOver;
    sheet.symbols.back().sign = frame;
    const auto full = count();
    EXPECT_EQ(full.first, plain.first + 1 + 2);  // The composite row has no sign of its own.
    EXPECT_EQ(full.second, plain.second + 3 + 2);

    const auto read = Parse(Serialize(drawing));
    ASSERT_TRUE(read.ok) << read.error;
    const auto& same = std::get<GeometricTolerance>(read.value.sheets[0].symbols[0].sign);
    EXPECT_EQ(same.more, frame.more);
    EXPECT_EQ(same.reach, ToleranceReach::AllOver);
}

TEST_F(DrawingDimensions, AreNotForIsometricViews) {
    const Model model({Body("body", Plate())});
    const auto geometry = Geometry(model);
    const auto anchor = PickAnchor(*geometry, {30.0, 0.2}, 1.0, false);
    ASSERT_TRUE(anchor.has_value());
    View view = TheView();
    view.pictorial = true;
    EXPECT_FALSE(MakeDimension(view, *geometry, {*anchor}, {0.0, 0.0}).ok);
}

Drawing FullDrawing(const Model& model) {
    Drawing drawing = NewDrawing();
    drawing.titleBlock.number = "SP-001";
    Sheet& sheet = drawing.sheets[0];
    const auto added = AddStandardViews(drawing, sheet, model);
    EXPECT_TRUE(added.ok) << added.error;
    const View& top = sheet.views[1];
    const auto geometry = model.Geometry(sheet, top);
    const auto dimension = [&](std::vector<spark3d::kernel::Vec2> clicks, spark3d::kernel::Vec2 text) -> Dimension& {
        std::vector<Anchor> picked;
        for (const auto& click : clicks) {
            picked.push_back(PickAnchor(*geometry, click, 1.0, false).value_or(Anchor{}));
        }
        const auto made = MakeDimension(top, *geometry, picked, text);
        EXPECT_TRUE(made.ok) << made.error;
        return *FindDimension(sheet, AddDimension(drawing, sheet, made.value));
    };
    dimension({{30.0, 40.0}}, {30.0, 47.0});
    dimension({{0.0, 30.0}}, {-6.0, 20.0}).tolerance = ToleranceKind::Deviation;
    sheet.dimensions.back().upper = 0.1;
    sheet.dimensions.back().lower = -0.2;
    dimension({{28.0, 20.0}}, {42.0, 28.0});
    Note note;
    note.view = top.id;
    note.tip = spark3d::kernel::Vec2{60.0, 10.0};
    note.at = {ToSheet(top, {60.0, 10.0}).u + 12.0, ToSheet(top, {60.0, 10.0}).v + 10.0};
    note.text = "Break sharp edges\n0.5 \u00d7 45\u00b0";
    AddNote(drawing, sheet, note);
    return drawing;
}

TEST(DrawingSheets, StandardViewsFitInBothProjections) {
    const Model model({Body("body", Plate())});
    for (const auto projection : {Projection::ThirdAngle, Projection::FirstAngle}) {
        Drawing drawing = NewDrawing();
        drawing.projection = projection;
        Sheet& sheet = drawing.sheets[0];
        ASSERT_TRUE(AddStandardViews(drawing, sheet, model).ok);
        ASSERT_EQ(sheet.views.size(), 4U);
        EXPECT_DOUBLE_EQ(sheet.views[0].scale, 2.0);
        std::vector<std::array<spark3d::kernel::Vec2, 2>> boxes;
        for (const auto& view : sheet.views) {
            const auto& geometry = *model.Geometry(sheet, view);
            boxes.push_back({ToSheet(view, geometry.low), ToSheet(view, geometry.high)});
        }
        boxes.push_back(TitleBlockArea(sheet));
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            EXPECT_GE(boxes[i][0].u, kFrameMargin);
            EXPECT_GE(boxes[i][0].v, kFrameMargin);
            EXPECT_LE(boxes[i][1].u, sheet.width - kFrameMargin);
            EXPECT_LE(boxes[i][1].v, sheet.height - kFrameMargin);
            for (std::size_t j = i + 1; j < boxes.size(); ++j) {
                const bool apart = boxes[i][1].u <= boxes[j][0].u || boxes[j][1].u <= boxes[i][0].u ||
                                   boxes[i][1].v <= boxes[j][0].v || boxes[j][1].v <= boxes[i][0].v;
                EXPECT_TRUE(apart) << i << " and " << j;
            }
        }
        const double topOverFront = sheet.views[1].at.v - sheet.views[0].at.v;
        EXPECT_EQ(topOverFront > 0.0, projection == Projection::ThirdAngle);
    }
}

TEST(DrawingSheets, ScalesAreReadAndWritten) {
    EXPECT_EQ(ScaleText(0.25), "1:4");
    EXPECT_EQ(ScaleText(2.0), "2:1");
    EXPECT_DOUBLE_EQ(ParseScale("1:4").value_or(0.0), 0.25);
    EXPECT_DOUBLE_EQ(ParseScale("5 : 1").value_or(0.0), 5.0);
    EXPECT_DOUBLE_EQ(ParseScale("0.5").value_or(0.0), 0.5);
    for (const char* bad : {"", "abc", "1:", "1:0", "-1:2", "1:2x", "1/2", "0"}) {
        EXPECT_FALSE(ParseScale(bad).has_value()) << bad;
    }
    EXPECT_DOUBLE_EQ(DetailScale(1.0), 2.0);
    EXPECT_DOUBLE_EQ(DetailScale(0.5), 1.0);
}

TEST(DrawingSheets, OverallDimensionsSpanTheView) {
    const Model model({Body("body", Plate())});
    Drawing drawing = NewDrawing();
    ASSERT_TRUE(AddStandardViews(drawing, drawing.sheets[0], model).ok);
    const View& front = drawing.sheets[0].views[0];
    const auto& geometry = *model.Geometry(drawing.sheets[0], front);
    const auto dimensions = OverallDimensions(front, geometry);
    ASSERT_EQ(dimensions.size(), 2U);
    EXPECT_NEAR(Measure(geometry, dimensions[0]).value_or(0.0), 60.0, 1.0e-6);
    EXPECT_NEAR(Measure(geometry, dimensions[1]).value_or(0.0), 20.0, 1.0e-6);
}

TEST(DrawingSheets, NoBodyMeansNoViews) {
    Drawing drawing = NewDrawing();
    EXPECT_FALSE(AddStandardViews(drawing, drawing.sheets[0], Model({})).ok);
    EXPECT_TRUE(drawing.sheets[0].views.empty());
}

TEST(DrawingSheets, TitleBlockTakesEmptyFieldsFromTheDocument) {
    Drawing drawing = NewDrawing();
    const Model none({});
    const auto has = [&](const std::string& text) {
        const auto sheet = Compose(drawing, 0, none, {"Bracket", "Steel", "2026-01-02"});
        return std::any_of(sheet.labels.begin(), sheet.labels.end(), [&](const Label& l) { return l.text == text; });
    };
    EXPECT_TRUE(has("Bracket"));
    EXPECT_TRUE(has("Steel"));
    EXPECT_TRUE(has("2026-01-02"));
    EXPECT_TRUE(has("1 / 1"));
    drawing.titleBlock.title = "Cover";
    EXPECT_TRUE(has("Cover"));
    EXPECT_EQ(drawing.titleBlock.author, "") << "The program never fills in a name by itself";
}

TEST(DrawingEditing, UndoesAndRedoesWholeSteps) {
    DrawingEditor editor;
    EXPECT_FALSE(editor.CanUndo());
    const auto empty = editor.ContentId();
    editor.Change("Add sheet", [](Drawing& drawing) { AddSheet(drawing); });
    const auto two = editor.ContentId();
    EXPECT_NE(two, empty);
    EXPECT_EQ(editor.UndoName(), "Add sheet");
    EXPECT_TRUE(editor.Undo());
    EXPECT_EQ(editor.Get().sheets.size(), 1U);
    EXPECT_EQ(editor.ContentId(), empty);
    EXPECT_TRUE(editor.Redo());
    EXPECT_EQ(editor.Get().sheets.size(), 2U);
    EXPECT_EQ(editor.ContentId(), two);
    EXPECT_TRUE(editor.Undo());
    editor.Change("Rename", [](Drawing& drawing) { drawing.sheets[0].name = "Cover"; });
    EXPECT_FALSE(editor.CanRedo());
    editor.Change("Nothing", [](Drawing&) {});
    EXPECT_EQ(editor.UndoName(), "Rename") << "A step that changes nothing is no step";
}

TEST(DrawingFile, ReadsWhatItWrote) {
    const Model model({Body("body", Plate())});
    Drawing drawing = FullDrawing(model);
    drawing.projection = Projection::FirstAngle;
    AddSheet(drawing);
    const std::string text = Serialize(drawing);
    const auto read = Parse(text);
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(Serialize(read.value), text);
    EXPECT_EQ(read.value.sheets.size(), 2U);
    EXPECT_EQ(read.value.sheets[0].dimensions.size(), 3U);
}

TEST(DrawingFile, RefusesDamagedText) {
    EXPECT_FALSE(Parse("").ok);
    EXPECT_FALSE(Parse("[1, 2]").ok);
    EXPECT_FALSE(Parse(R"({"version": 99})").ok);
    Drawing drawing = NewDrawing();
    AddView(drawing, drawing.sheets[0], BaseView(StandardView::Front));
    std::string text = Serialize(drawing);
    ASSERT_TRUE(Parse(text).ok);
    drawing.sheets[0].views[0].scale = 0.0;
    EXPECT_FALSE(Parse(Serialize(drawing)).ok);
    drawing.sheets[0].views[0].scale = 1.0;
    drawing.sheets[0].views[0].parent = 77;
    EXPECT_FALSE(Parse(Serialize(drawing)).ok);
}

TEST(DrawingFile, WritesDxf) {
    const Model model({Body("body", Plate())});
    const Drawing drawing = FullDrawing(model);
    const auto sheet = Compose(drawing, 0, model, {"Plate", "Steel", "2026-01-02"});
    EXPECT_TRUE(sheet.lost.empty());
    EXPECT_TRUE(sheet.errors.empty());
    const auto path = TempFile("plate.dxf");
    const auto written = ExportDxf(sheet, path);
    ASSERT_TRUE(written.ok) << written.error;
    std::ostringstream content;
    content << std::ifstream(path).rdbuf();
    const std::string text = content.str();
    EXPECT_NE(text.find("AC1009"), std::string::npos);
    EXPECT_NE(text.find("$INSUNITS\n70\n4\n"), std::string::npos) << "Millimetres";
    EXPECT_NE(text.find("%%c16"), std::string::npos);
    EXPECT_NE(text.find("CIRCLE"), std::string::npos);
    EXPECT_TRUE(text.ends_with("0\nEOF\n"));
    EXPECT_NE(text.find("0.5 \xD7 45%%d"), std::string::npos) << "In the ANSI_1252 code page";
    EXPECT_FALSE(ExportDxf(sheet, TempFile("missing") / "folder" / "plate.dxf").ok);
}

#ifdef SPARK3D_DWG_PROGRAM
TEST(DrawingFile, WritesDwg) {
    const Model model({Body("body", Plate())});
    Drawing drawing = FullDrawing(model);
    drawing.sheets[0].notes.push_back({9999, 0, {30.0, 30.0}, "Gr\u00F6\u00DFe \"A\" 5 \u03A9 C:\\new", 3.5, {}});
    const auto sheet = Compose(drawing, 0, model, {"Plate", "Steel", "2026-01-02"});
    const auto path = TempFile("plate.dwg");
    std::ofstream(path) << "an older file, which is replaced";
    const auto written = ExportDwg(sheet, path, SPARK3D_DWG_PROGRAM);
    ASSERT_TRUE(written.ok) << written.error;
    std::ostringstream content;
    content << std::ifstream(path, std::ios::binary).rdbuf();
    const std::string text = content.str();
    EXPECT_TRUE(text.starts_with("AC1015")) << "AutoCAD 2000";
    EXPECT_GT(text.size(), 5000U);
    EXPECT_FALSE(ExportDwg(sheet, TempFile("missing") / "folder" / "plate.dwg", SPARK3D_DWG_PROGRAM).ok);
    EXPECT_FALSE(ExportDwg(sheet, path, "no-such-program").ok);

#ifdef SPARK3D_DWG2DXF_EXECUTABLE
    // libdxfrw is another program than the one that wrote the file.
    const auto back = TempFile("plate-back.dxf");
    ASSERT_EQ(spark3d::process::RunDwg2Dxf(SPARK3D_DWG2DXF_EXECUTABLE, path, back, std::chrono::seconds(30)), "");
    ASSERT_TRUE(ExportDxf(sheet, TempFile("plate-direct.dxf")).ok);
    const auto count = [](const std::filesystem::path& file, const std::string& entity) {
        std::ifstream in(file);
        std::string code;
        std::string value;
        int found = 0;
        while (std::getline(in, code) && std::getline(in, value)) {
            while (!value.empty() && value.back() == '\r') {
                value.pop_back();
            }
            found += std::atoi(code.c_str()) == 0 && value == entity ? 1 : 0;
        }
        return found;
    };
    for (const char* entity : {"LINE", "CIRCLE", "ARC", "SOLID", "TEXT"}) {
        EXPECT_EQ(count(back, entity), count(TempFile("plate-direct.dxf"), entity)) << entity;
    }
    EXPECT_GT(count(back, "LINE"), 10);
    content.str({});
    content << std::ifstream(back).rdbuf();
    const std::string read = content.str();
    EXPECT_NE(read.find("VISIBLE"), std::string::npos) << "A layer";
    EXPECT_NE(read.find("0.5 \u00D7 45%%d"), std::string::npos) << "libdxfrw writes UTF-8";
    EXPECT_NE(read.find("Gr\u00F6\u00DFe \"A\" 5 "), std::string::npos);
    EXPECT_NE(read.find("C:\\new"), std::string::npos);
#endif
}
#endif

// --- Broken views, symbols and tables ---

/// A long bar with a hole near each end.
Shape Bar() {
    auto bar = KernelAdapter::MakeBox(500.0, 40.0, 20.0).value;
    for (const double x : {20.0, 480.0}) {
        const auto drill = KernelAdapter::MakeCylinder(8.0, 40.0, {{x, 20.0, -10.0}, {0.0, 0.0, 1.0}});
        bar = KernelAdapter::Boolean(bar, drill.value, BooleanOp::Cut).value;
    }
    return bar;
}

TEST(DrawingBreaks, PlacesMapToTheSheetAndBack) {
    View view = BaseView(StandardView::Front, 0.5);
    ASSERT_TRUE(AddBreak(view, {100.0, 3.0}, {400.0, 8.0}));
    EXPECT_NEAR(ToSheet(view, {50.0, 0.0}).u, 125.0, 1.0e-9);
    EXPECT_NEAR(ToSheet(view, {100.0, 0.0}).u, 150.0, 1.0e-9);
    EXPECT_NEAR(ToSheet(view, {400.0, 0.0}).u, 150.0 + kBreakGap, 1.0e-9);
    EXPECT_NEAR(ToSheet(view, {500.0, 7.0}).u, 200.0 + kBreakGap, 1.0e-9);
    EXPECT_NEAR(ToSheet(view, {500.0, 7.0}).v, 153.5, 1.0e-9);
    ASSERT_TRUE(AddBreak(view, {50.0, 0.0}, {120.0, 0.0})) << "Breaks that overlap become one";
    EXPECT_EQ(BreaksOf(view, true).size(), 1U);
    ASSERT_TRUE(AddBreak(view, {420.0, 0.0}, {450.0, 0.0}));
    ASSERT_TRUE(AddBreak(view, {0.0, 2.0}, {1.0, 18.0}));
    for (const double u : {0.0, 49.0, 77.0, 401.0, 430.0, 500.0}) {
        for (const double v : {0.0, 5.0, 19.0}) {
            const auto back = FromSheet(view, ToSheet(view, {u, v}));
            EXPECT_NEAR(back.u, u, 1.0e-6);
            EXPECT_NEAR(back.v, v, 1.0e-6);
        }
    }
    EXPECT_FALSE(AddBreak(view, {460.0, 0.0}, {465.0, 0.0})) << "Too short to leave anything out";
}

TEST(DrawingBreaks, LeaveOutTheMiddleAndKeepTheRealSize) {
    const Model model({Body("body", Bar())});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int front = AddView(drawing, sheet, BaseView(StandardView::Front));
    const int above = AddView(drawing, sheet, Child(front, ViewKind::Projected, {0.0, 1.0}));
    const int beside = AddView(drawing, sheet, Child(front, ViewKind::Projected, {1.0, 0.0}));
    for (auto& dimension : OverallDimensions(*FindView(sheet, front), *model.Geometry(sheet, *FindView(sheet, front)))) {
        AddDimension(drawing, sheet, dimension);
    }
    ASSERT_TRUE(AddBreak(*FindView(sheet, front), {60.0, 0.0}, {440.0, 0.0}));
    UpdateDependents(drawing, sheet);
    EXPECT_EQ(FindView(sheet, above)->breaks.size(), 1U) << "The view above has the same width";
    EXPECT_TRUE(FindView(sheet, beside)->breaks.empty());

    const auto graphics = Compose(drawing, 0, model, {});
    const double left = 100.0 + 60.0;
    for (const auto& stroke : graphics.strokes) {
        if (stroke.owner != front && stroke.owner != above) {
            continue;
        }
        for (const auto& p : stroke.curve.points) {
            EXPECT_LT(p.u, 100.0 + 120.0 + kBreakGap + 6.0);
        }
        const bool isOutline = stroke.pen == Pen::Outline;
        const auto [low, high] = std::minmax_element(stroke.curve.points.begin(), stroke.curve.points.end(),
                                                     [](const auto& a, const auto& b) { return a.u < b.u; });
        EXPECT_FALSE(isOutline && low->u < left + 0.1 && high->u > left + kBreakGap - 0.1) << "Nothing is drawn across the gap";
    }
    EXPECT_TRUE(std::any_of(graphics.labels.begin(), graphics.labels.end(), [](const Label& l) { return l.text == "500"; }));

    FindView(sheet, front)->breaks.clear();
    UpdateDependents(drawing, sheet);
    EXPECT_TRUE(FindView(sheet, above)->breaks.empty());
}

TEST(DrawingTables, FindTheHolesThatTheViewerSees) {
    auto shape = Plate(100.0);
    const auto blind = KernelAdapter::MakeCylinder(3.0, 20.0, {{80.0, 10.0, 12.0}, {0.0, 0.0, 1.0}});
    const auto bore = KernelAdapter::MakeCylinder(6.0, 20.0, {{60.0, 30.0, 15.0}, {0.0, 0.0, 1.0}});
    const auto through = KernelAdapter::MakeCylinder(3.0, 60.0, {{60.0, 30.0, -10.0}, {0.0, 0.0, 1.0}});
    for (const auto& tool : {blind.value, bore.value, through.value}) {
        shape = KernelAdapter::Boolean(shape, tool, BooleanOp::Cut).value;
    }
    const auto boss = KernelAdapter::MakeCylinder(5.0, 30.0, {{45.0, 10.0, 0.0}, {0.0, 0.0, 1.0}});
    shape = KernelAdapter::Boolean(shape, boss.value, BooleanOp::Fuse).value;
    const Model model({Body("body", shape)});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int top = AddView(drawing, sheet, BaseView(StandardView::Top));
    const int bottom = AddView(drawing, sheet, BaseView(StandardView::Bottom));
    const auto rows = HoleRows(model.Geometry(sheet, *FindView(sheet, top))->holes, {0.0, 0.0});
    ASSERT_EQ(rows.size(), 3U) << "A boss is no hole";
    EXPECT_EQ(rows[0].tag, "A1");
    EXPECT_EQ(rows[0].size, "Ø6 THRU \u2334Ø12 \u21a75");
    EXPECT_NEAR(rows[0].distance.u, 60.0, 1.0e-3);
    EXPECT_NEAR(rows[0].distance.v, 30.0, 1.0e-3);
    EXPECT_EQ(rows[1].size, "Ø6 \u21a78");
    const auto iso = HoleRows(model.Geometry(sheet, *FindView(sheet, top))->holes, {0.0, 0.0}, 1.0, DimensionStandard::Iso);
    EXPECT_EQ(iso[0].size, "Ø6 THRU, C'BORE Ø12 x 5");
    EXPECT_EQ(iso[1].size, "Ø6 x 8 DEEP");
    EXPECT_EQ(HoleRows(model.Geometry(sheet, *FindView(sheet, top))->holes, {0.0, 0.0}, 25.4)[0].size, "Ø.236 THRU \u2334Ø.472 \u21a7.197");
    EXPECT_EQ(rows[2].tag, "C1");
    EXPECT_EQ(rows[2].size, "Ø16 THRU");
    // From below, the blind hole and the counterbore are out of sight.
    const auto below = HoleRows(model.Geometry(sheet, *FindView(sheet, bottom))->holes, {0.0, 0.0});
    ASSERT_EQ(below.size(), 2U);
    EXPECT_EQ(below[0].size, "Ø6 THRU");
}

bool Shows(const SheetGraphics& graphics, int owner, const std::string& text) {
    return std::any_of(graphics.labels.begin(), graphics.labels.end(), [&](const Label& l) { return l.owner == owner && l.text == text; });
}

TEST(DrawingTables, AHoleInABreakIsListedButNotMarked) {
    const auto drill = KernelAdapter::MakeCylinder(3.0, 60.0, {{250.0, 10.0, -10.0}, {0.0, 0.0, 1.0}});
    const Model model({Body("body", KernelAdapter::Boolean(Bar(), drill.value, BooleanOp::Cut).value)});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int top = AddView(drawing, sheet, BaseView(StandardView::Top));
    const int front = AddView(drawing, sheet, BaseView(StandardView::Front));
    const int table = AddTable(drawing, sheet, {0, TableKind::Holes, {200.0, 280.0}, top, {0.0, 0.0}, {}});
    FindView(sheet, front)->hiddenLines = true;
    const auto count = [&] {
        const auto graphics = Compose(drawing, 0, model, {});
        return std::pair(std::count_if(graphics.labels.begin(), graphics.labels.end(),
                                       [&](const Label& l) { return l.owner == table && l.text == "A1"; }),
                         std::count_if(graphics.strokes.begin(), graphics.strokes.end(), [](const auto& s) { return s.owner != 0 && s.pen == Pen::Center; }));
    };
    const auto whole = count();
    EXPECT_EQ(whole.first, 2) << "In the table and beside the hole";
    EXPECT_EQ(whole.second, 9) << "Three crosses from above and three lines from the front";
    for (const int id : {top, front}) {
        ASSERT_TRUE(AddBreak(*FindView(sheet, id), {100.0, 0.0}, {400.0, 0.0}));
    }
    const auto broken = count();
    EXPECT_EQ(broken.first, 1);
    EXPECT_EQ(broken.second, 6) << "Only the holes near the ends keep theirs";
}

TEST(DrawingTables, BalloonsHaveTheNumberOfTheirPart) {
    const Model model({Body("one", Plate()), Body("two", Bar())});
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int view = AddView(drawing, sheet, BaseView(StandardView::Front));
    DocumentInfo info;
    info.parts = {{{"one"}, "P-1", "Plate", "Steel"}, {{"two", "three"}, "P-2", "Bar", "Steel"}};
    const int balloon = AddSymbol(drawing, sheet, {0, view, {5.0, 5.0}, {40.0, 200.0}, Balloon{"three"}});
    const int gone = AddSymbol(drawing, sheet, {0, view, {5.0, 5.0}, {60.0, 200.0}, Balloon{"four"}});
    const int list = AddTable(drawing, sheet, {0, TableKind::Parts, TablePlace(sheet, TableKind::Parts), 0, {}, {}});
    const auto graphics = Compose(drawing, 0, model, info);
    EXPECT_TRUE(Shows(graphics, balloon, "2"));
    EXPECT_TRUE(Shows(graphics, gone, "?"));
    EXPECT_EQ(graphics.lost, std::vector<int>{gone});
    EXPECT_TRUE(Shows(graphics, list, "Bar"));
    EXPECT_TRUE(Shows(graphics, list, "2")) << "Two equal bodies share a line";
    ASSERT_EQ(graphics.areas.size(), 1U);
    EXPECT_NEAR(graphics.areas[0].low.v, TitleBlockArea(sheet)[1].v, 1.0e-9) << "It stands on the title block";

    ResizeSheet(sheet, 594.0, 420.0);
    EXPECT_NEAR(FindTable(sheet, list)->at.u, 584.0, 1.0e-9);
    EXPECT_NEAR(FindTable(sheet, list)->at.v, 50.0, 1.0e-9);
    Remove(sheet, view);
    EXPECT_TRUE(sheet.symbols.empty());
    EXPECT_EQ(sheet.tables.size(), 1U);
}

/// J1 at the left with two wires to J2 at the right, and one to loose ends at a branch.
DocumentInfo WithCable() {
    HarnessSheet cable{"cable", "Harness"};
    cable.runs = {{{0, 0}, {300, 0}, 300, 6.5, 3}, {{300, 0}, {500, 0}, 200, 5, 2}, {{300, 0}, {300, 100}, 100, 3, 1}};
    cable.ends = {{"J1", "Connector 2 x 2", {0, 0}, {-1, 0}}, {"J2", "ABC-2", {500, 0}, {1, 0}}, {"J3", "", {300, 100}, {0, 1}}};
    cable.wires = {{"W1", "J1.1", "J2.2", "0.75 mm²", "red", "+12V", 500}, {"W2", "J1.2", "J2.1", "0.75 mm²", "", "", 500}};
    cable.pins = {{"J1", "1", "W1", "+12V"}, {"J1", "2", "W2", ""}, {"J1", "3", "", ""}};
    DocumentInfo info;
    info.harnesses = {cable};
    return info;
}

TEST(DrawingHarness, FitsTheSheetAndShowsItsParts) {
    const auto info = WithCable();
    for (const auto& [width, height] : {std::pair{420.0, 297.0}, std::pair{297.0, 210.0}, std::pair{1189.0, 841.0}}) {
        Drawing drawing = NewDrawing();
        Sheet& sheet = drawing.sheets[0];
        ResizeSheet(sheet, width, height);
        const auto ids = PlaceHarness(drawing, sheet, info, "cable", {TableKind::Harness, TableKind::HarnessWires, TableKind::HarnessPins}, 0.0);
        ASSERT_EQ(ids.size(), 3U);
        const auto graphics = Compose(drawing, 0, Model({}), info);
        EXPECT_TRUE(graphics.lost.empty());
        for (const char* text : {"J1", "J2", "J3", "ABC-2", "300", "200", "100", "Ø6.5, 3 WIRES"}) {
            EXPECT_TRUE(Shows(graphics, ids[0], text)) << text;
        }
        EXPECT_TRUE(Shows(graphics, ids[1], "J2.2"));
        EXPECT_TRUE(Shows(graphics, ids[2], "-")) << "a free pin";
        ASSERT_EQ(graphics.areas.size(), 3U);
        for (std::size_t i = 0; i < 3; ++i) {
            const auto& area = graphics.areas[i];
            EXPECT_GE(area.low.u, kFrameMargin);
            EXPECT_GE(area.low.v, kFrameMargin);
            EXPECT_LE(area.high.u, width - kFrameMargin);
            EXPECT_LE(area.high.v, height - kFrameMargin);
            for (std::size_t j = 0; j < i; ++j) {
                const auto& other = graphics.areas[j];
                EXPECT_TRUE(area.high.u <= other.low.u || other.high.u <= area.low.u || area.high.v <= other.low.v || other.high.v <= area.low.v);
            }
        }
        EXPECT_DOUBLE_EQ(MainScale(sheet), FindTable(sheet, ids[0])->scale) << "the title block names it";
    }
}

TEST(DrawingHarness, IsSavedAndSaysWhenTheCableIsGone) {
    auto info = WithCable();
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    EXPECT_TRUE(PlaceHarness(drawing, sheet, info, "other", {TableKind::Harness}, 0.0).empty());
    const auto ids = PlaceHarness(drawing, sheet, info, "cable", {TableKind::Harness, TableKind::HarnessWires}, 0.2);
    const auto read = Parse(Serialize(drawing));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(Serialize(read.value), Serialize(drawing));
    const auto* table = FindTable(read.value.sheets[0], ids[0]);
    ASSERT_NE(table, nullptr);
    EXPECT_EQ(table->source, "cable");
    EXPECT_DOUBLE_EQ(table->scale, 0.2);

    info.harnesses[0].problem = "A cable that forms a ring cannot be laid flat";
    auto graphics = Compose(drawing, 0, Model({}), info);
    EXPECT_EQ(graphics.lost, std::vector<int>{ids[0]}) << "the wire list still works";
    EXPECT_TRUE(Shows(graphics, ids[0], "A cable that forms a ring cannot be laid flat"));
    graphics = Compose(drawing, 0, Model({}), {});
    EXPECT_EQ(graphics.lost, ids);
}

TEST(DrawingTables, LastRevisionGoesIntoTheTitleBlock) {
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    AddTable(drawing, sheet, {0, TableKind::Revisions, TablePlace(sheet, TableKind::Revisions), 0, {}, {{"A", "First issue", "2026-01-05"}, {"B", "Larger hole", "2026-02-01"}}});
    const Model model({});
    EXPECT_TRUE(Shows(Compose(drawing, 0, model, {}), 0, "B"));
    drawing.titleBlock.revision = "7";
    EXPECT_TRUE(Shows(Compose(drawing, 0, model, {}), 0, "7"));
}

/// A drawing with one of every sign and table.
Drawing EverySign() {
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    const int view = AddView(drawing, sheet, BaseView(StandardView::Top));
    AddBreak(*FindView(sheet, view), {30.0, 0.0}, {50.0, 0.0});
    double v = 20.0;
    const auto add = [&](auto sign) {
        AddSymbol(drawing, sheet, {0, view, {0.0, 10.0}, {30.0 + v, v}, sign});
        v += 10.0;
    };
    add(Balloon{"body"});
    add(Datum{});
    for (const auto process : {SurfaceProcess::Any, SurfaceProcess::Machined, SurfaceProcess::NotMachined}) {
        add(SurfaceTexture{process, "Ra 3.2"});
    }
    for (int i = 0; i <= static_cast<int>(Characteristic::TotalRunout); ++i) {
        add(GeometricTolerance{static_cast<Characteristic>(i), true, "0.1(M)", {"A", "B(L)"}});
    }
    for (int i = 0; i <= static_cast<int>(WeldKind::Edge); ++i) {
        const WeldSign sign{static_cast<WeldKind>(i), "5", "30-60", "60\u00b0", "2", static_cast<WeldContour>(i % 4), "G"};
        Weld weld;
        weld.arrow = i % 3 == 1 ? std::nullopt : std::optional(sign);
        weld.other = i % 3 == 0 ? std::nullopt : std::optional(sign);
        weld.tail = "141";
        weld.allAround = i % 2 == 0;
        weld.onSite = i % 2 == 1;
        weld.staggered = i % 3 == 2;
        weld.standard = i % 4 < 2 ? WeldStandard::Aws : WeldStandard::Iso;
        add(weld);
    }
    AddTable(drawing, sheet, {0, TableKind::Parts, {400.0, 60.0}, 0, {}, {}});
    AddTable(drawing, sheet, {0, TableKind::Holes, {200.0, 280.0}, view, {1.0, 2.0}, {}});
    AddTable(drawing, sheet, {0, TableKind::Revisions, {410.0, 287.0}, 0, {}, {{"A", "First issue", "2026-01-05"}}});
    return drawing;
}

TEST(DrawingSymbols, AreDrawnAndSaved) {
    const Drawing drawing = EverySign();
    const Model model({Body("body", Plate())});
    const auto graphics = Compose(drawing, 0, model, {});
    for (const auto& symbol : drawing.sheets[0].symbols) {
        EXPECT_TRUE(std::any_of(graphics.strokes.begin(), graphics.strokes.end(), [&](const Stroke& s) { return s.owner == symbol.id; }));
        EXPECT_TRUE(std::any_of(graphics.fills.begin(), graphics.fills.end(), [&](const Fill& f) { return f.owner == symbol.id; }));
    }
    EXPECT_EQ(std::get<Datum>(drawing.sheets[0].symbols[1].sign).letter, "A") << "The first free letter";
    EXPECT_TRUE(std::none_of(graphics.labels.begin(), graphics.labels.end(), [](const Label& l) { return l.text.find("(M)") != std::string::npos; }));

    const std::string text = Serialize(drawing);
    const auto read = Parse(text);
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(Serialize(read.value), text);
    ASSERT_TRUE(ExportDxf(graphics, TempFile("signs.dxf")).ok);
}

TEST(DrawingFile, ReadsVersionOne) {
    std::string text = Serialize(NewDrawing());
    const auto drop = [&text](const std::string& part) {
        const auto at = text.find(part);
        ASSERT_NE(at, std::string::npos) << part;
        text.erase(at, part.size());
    };
    drop("\"symbols\":[],");
    drop("\"tables\":[],");
    drop("\"centers\":[],");
    drop("\"sketches\":[],");
    drop("\"pictures\":[],");
    drop("\"partOrder\":[],");
    text.replace(text.find("\"version\":6"), 11, "\"version\":1");
    const auto read = Parse(text);
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.value.sheets.size(), 1U);
}

/// A shaft of diameter 12 and length 40 with a cut thread. The exact search for its hidden lines did
/// not end, so opening a drawing of it froze the program.
Shape ThreadedShaft() {
    const auto shaft = KernelAdapter::MakeCylinder(6.0, 40.0);
    const auto faces = KernelAdapter::EnumerateFaces(shaft.value);
    for (int i = 0; i < static_cast<int>(faces.size()); ++i) {
        const auto cut = spark3d::kernel::CutThread(shaft.value, {i, 1.75, 30.0});
        if (cut.ok) {
            return cut.value;
        }
    }
    ADD_FAILURE() << "no thread";
    return {};
}

TEST(DrawingViews, ThreadsAreDrawnWithTheirEdges) {
    std::vector<ModelBody> bodies;
    bodies.push_back(Body("shaft", ThreadedShaft()));
    const Model model(std::move(bodies));
    const Sheet sheet;
    const auto front = model.Geometry(sheet, BaseView(StandardView::Front));
    EXPECT_EQ(front->error, "");
    EXPECT_NEAR(front->high.u - front->low.u, 12.0, 0.02);
    EXPECT_NEAR(front->high.v - front->low.v, 40.0, 0.02);
    EXPECT_GT(CountLines(*front, LineClass::Visible), 20);
    EXPECT_GT(std::count_if(front->edges.begin(), front->edges.end(), [](const auto& edge) { return edge.visible; }), 10);
    // The end without a thread is still an exact circle.
    const auto top = model.Geometry(sheet, BaseView(StandardView::Top));
    EXPECT_TRUE(std::any_of(top->curves.begin(), top->curves.end(), [](const DrawnCurve& drawn) {
        return drawn.curve.kind == Curve::Kind::Arc && std::abs(drawn.curve.radius - 6.0) < 1.0e-9 && drawn.curve.sweep > 6.28;
    }));
}

TEST(DrawingViews, ConesBesideAThreadKeepTheirTips) {
    std::vector<ModelBody> bodies;
    bodies.push_back(Body("shaft", ThreadedShaft()));
    const auto cone = KernelAdapter::MakeCone(8.0, 0.0, 50.0, {{40.0, 0.0, 0.0}, {0.0, 0.0, 1.0}});
    ASSERT_TRUE(cone.ok) << cone.error;
    bodies.push_back(Body("cone", cone.value));
    const Model model(std::move(bodies));
    const auto front = model.Geometry(Sheet{}, BaseView(StandardView::Front));
    EXPECT_NEAR(front->high.v, 50.0, 1.0e-6);
}

/// Waits until a model has nothing to do. False after a minute.
bool Finish(const Model& model) {
    for (int i = 0; i < 6000 && model.Waiting() > 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return model.Waiting() == 0;
}

class DrawingInBackground : public testing::Test {
protected:
    DrawingInBackground() { Model::patience = std::chrono::milliseconds(0); }
    ~DrawingInBackground() override { Model::patience = usual_; }

private:
    std::chrono::milliseconds usual_ = Model::patience;
};

TEST_F(DrawingInBackground, ViewsComeLater) {
    std::vector<ModelBody> bodies;
    bodies.push_back(Body("shaft", ThreadedShaft()));
    Model model(std::move(bodies));
    std::atomic<int> calls = 0;
    model.WorkInBackground();
    model.OnFinished([&calls]() { ++calls; });

    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets.front();
    ASSERT_TRUE(AddStandardViews(drawing, sheet, model).ok);
    ASSERT_EQ(sheet.views.size(), 4U);
    const auto early = model.Geometry(sheet, sheet.views.front());
    ASSERT_TRUE(early->pending);
    EXPECT_NEAR(early->high.v - early->low.v, 40.0, 4.0);
    EXPECT_GT(model.Waiting(), 0);
    EXPECT_TRUE(Compose(drawing, 0, model, {}).pending);

    ASSERT_TRUE(Finish(model));
    EXPECT_GE(calls, 4);
    const auto graphics = Compose(drawing, 0, model, {});
    EXPECT_FALSE(graphics.pending);
    EXPECT_TRUE(graphics.errors.empty());
    EXPECT_FALSE(model.Geometry(sheet, sheet.views.front())->curves.empty());
}

TEST_F(DrawingInBackground, StoppedViewsWaitUntilContinue) {
    std::vector<ModelBody> bodies;
    bodies.push_back(Body("plate", Plate()));
    Model model(std::move(bodies));
    model.WorkInBackground();
    model.Stop();
    const Sheet sheet;
    EXPECT_TRUE(model.Geometry(sheet, BaseView(StandardView::Top))->pending);
    EXPECT_EQ(model.Waiting(), 0);
    EXPECT_TRUE(model.IsStopped());
    model.Continue();
    static_cast<void>(model.Geometry(sheet, BaseView(StandardView::Top)));
    ASSERT_TRUE(Finish(model));
    EXPECT_FALSE(model.Geometry(sheet, BaseView(StandardView::Top))->pending);
}

TEST_F(DrawingInBackground, ModelCanGoAwayWhileItWorks) {
    std::vector<ModelBody> bodies;
    bodies.push_back(Body("shaft", ThreadedShaft()));
    auto model = std::make_unique<Model>(std::move(bodies));
    std::atomic<bool> gone = false;
    std::atomic<bool> late = false;
    model->WorkInBackground();
    model->OnFinished([&]() { late = late || gone; });
    const Sheet sheet;
    for (const auto side : {StandardView::Front, StandardView::Top, StandardView::Isometric}) {
        static_cast<void>(model->Geometry(sheet, BaseView(side)));
    }
    model.reset();
    gone = true;
    // Another model is served after the work for the old one was dropped.
    std::vector<ModelBody> others;
    others.push_back(Body("plate", Plate()));
    Model next(std::move(others));
    next.WorkInBackground();
    static_cast<void>(next.Geometry(sheet, BaseView(StandardView::Top)));
    ASSERT_TRUE(Finish(next));
    EXPECT_FALSE(late);
}

} // namespace
