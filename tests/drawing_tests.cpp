#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing.hpp"
#include "spark3d/drawing/drawing_editor.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/drawing/view_geometry.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <sstream>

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
        RememberPlaces(*geometry, made.value);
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
    EXPECT_EQ(DimensionText(d, 20.0), "\u00d820 +0.1/-0.05");
    d.tolerance = ToleranceKind::Limits;
    EXPECT_EQ(DimensionText(d, 20.0), "\u00d820.1/19.95");
    EXPECT_EQ(NumberText(-0.0001, 2), "0");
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

} // namespace
