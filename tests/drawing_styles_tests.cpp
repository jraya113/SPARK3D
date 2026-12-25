// Styles, layers, own symbols, magnetic lines, and what the user chooses about lists and balloons.

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/drawing/template.hpp"
#include "spark3d/drawing/view_geometry.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

namespace {

using namespace spark3d::drawing;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Vec2;

class DrawingStylesTest : public testing::Test {
protected:
    DrawingStylesTest()
        : model_({Block()}) {
        View front;
        front.frame = FrameOf(StandardView::Front);
        front.centerMarks = false;
        view_ = PlaceView(drawing_, Paper(), model_, front, {200.0, 180.0});
    }

    static ModelBody Block() {
        ModelBody body{"block", KernelAdapter::MakeBox(80.0, 20.0, 40.0).value, {}};
        for (std::size_t i = 0; i < KernelAdapter::EnumerateEdges(body.shape).size(); ++i) {
            body.edgeIds.push_back("edge" + std::to_string(i));
        }
        return body;
    }
    Sheet& Paper() { return drawing_.sheets[0]; }
    [[nodiscard]] SheetGraphics Draw() const { return Compose(drawing_, 0, model_, info_); }

    /// Measures from one place in the view to another one, with the text at `text`.
    int Measured(const Vec2& from, const Vec2& to, const Vec2& text) {
        const View& view = *FindView(std::as_const(Paper()), view_);
        const auto geometry = model_.Geometry(Paper(), view);
        const auto a = PickAnchor(*geometry, from, 0.5, false);
        const auto b = PickAnchor(*geometry, to, 0.5, false);
        EXPECT_TRUE(a && b);
        auto made = MakeDimension(view, *geometry, {a.value_or(Anchor{}), b.value_or(Anchor{})}, text);
        EXPECT_TRUE(made.ok) << made.error;
        return AddDimension(drawing_, Paper(), std::move(made.value));
    }
    int Width() { return Measured({0.0, 0.0}, {80.0, 0.0}, {40.0, -15.0}); }

    static const Label* Find(const SheetGraphics& graphics, int owner, const std::string& text) {
        const auto it = std::find_if(graphics.labels.begin(), graphics.labels.end(), [&](const Label& each) { return each.owner == owner && each.text == text; });
        return it == graphics.labels.end() ? nullptr : &*it;
    }
    /// How many millimeters of lines an item has.
    static double LengthOf(const SheetGraphics& graphics, int owner) {
        double sum = 0.0;
        for (const auto& stroke : graphics.strokes) {
            for (std::size_t i = 0; stroke.owner == owner && i + 1 < stroke.curve.points.size(); ++i) {
                const auto& points = stroke.curve.points;
                sum += std::hypot(points[i + 1].u - points[i].u, points[i + 1].v - points[i].v);
            }
        }
        return sum;
    }
    static std::string ReadBack(const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    Model model_;
    Drawing drawing_ = NewDrawing();
    DocumentInfo info_{};
    int view_ = 0;
};

TEST_F(DrawingStylesTest, ADimensionLooksLikeItsStyle) {
    const int id = Width();
    const auto before = Draw();
    ASSERT_TRUE(Find(before, id, "80"));
    EXPECT_DOUBLE_EQ(Find(before, id, "80")->height, 3.5);

    DimensionStyle large;
    large.id = NextStyleId(drawing_.styles);
    large.name = "Large";
    large.height = 7.0;
    large.font = "Courier New";
    large.head = ArrowHead::Open;
    drawing_.styles.dimensions.push_back(large);
    FindDimension(Paper(), id)->style = large.id;
    const auto after = Draw();
    ASSERT_TRUE(Find(after, id, "80"));
    EXPECT_DOUBLE_EQ(Find(after, id, "80")->height, 7.0);
    EXPECT_EQ(Find(after, id, "80")->font, "Courier New");
    EXPECT_EQ(std::count_if(before.fills.begin(), before.fills.end(), [&](const Fill& each) { return each.owner == id; }), 2);
    EXPECT_EQ(std::count_if(after.fills.begin(), after.fills.end(), [&](const Fill& each) { return each.owner == id; }), 0) << "Open arrows are lines";

    drawing_.styles.dimensions.pop_back();
    EXPECT_DOUBLE_EQ(Find(Draw(), id, "80")->height, 3.5) << "Without its style it looks like the others";
}

TEST_F(DrawingStylesTest, TheTextStandsWhereTheStyleSays) {
    const int id = Width();
    const double broken = LengthOf(Draw(), id);
    drawing_.styles.dimensions[0].place = TextPlace::Above;
    const auto above = Draw();
    EXPECT_GT(LengthOf(above, id), broken + 3.0) << "The line goes on below the text";
    drawing_.standard = DimensionStandard::Iso;
    drawing_.styles.dimensions[0].place = TextPlace::InLine;
    EXPECT_NEAR(LengthOf(Draw(), id), broken, 1.0e-6);
    drawing_.styles.dimensions[0].place = TextPlace::Standard;
    EXPECT_NEAR(LengthOf(Draw(), id), LengthOf(above, id), 1.0e-6);
}

TEST_F(DrawingStylesTest, ASizeCanAlsoBeInTheOtherUnit) {
    const int id = Width();
    drawing_.styles.dimensions[0].hasOtherUnit = true;
    EXPECT_TRUE(Find(Draw(), id, " [3.150]"));
    info_.unit = 25.4;
    EXPECT_TRUE(Find(Draw(), id, " [80]"));
}

TEST_F(DrawingStylesTest, LinesLeaveAGapAroundTheTextsOfOthers) {
    const int upright = Measured({0.0, 0.0}, {0.0, 40.0}, {50.0, 20.0});
    const int level = Measured({0.0, 0.0}, {80.0, 0.0}, {15.0, 20.0}); // Its line runs through the 40.
    const auto isCrossed = [&]() {
        const auto graphics = Draw();
        const auto* label = Find(graphics, upright, "40");
        EXPECT_TRUE(label);
        const Vec2 middle{label->at.u + 0.5 * TextWidth("40", label->height), label->at.v + 0.5 * label->height};
        return std::any_of(graphics.strokes.begin(), graphics.strokes.end(), [&](const Stroke& stroke) {
            const auto& p = stroke.curve.points;
            return stroke.owner == level && std::abs(p[0].v - p[1].v) < 1.0e-6 && std::abs(p[0].v - middle.v) < label->height && std::min(p[0].u, p[1].u) < middle.u &&
                   std::max(p[0].u, p[1].u) > middle.u;
        });
    };
    EXPECT_FALSE(isCrossed());
    EXPECT_GT(LengthOf(Draw(), level), 50.0) << "The rest of the line stays";
    drawing_.styles.clearsTexts = false;
    EXPECT_TRUE(isCrossed());
}

TEST_F(DrawingStylesTest, TextsHaveTheFontAndTheHeightOfTheirStyle) {
    TextStyle style{NextStyleId(drawing_.styles), "Heading", "Times New Roman", 5.0, true, true};
    drawing_.styles.texts.push_back(style);
    Note note;
    note.at = {50.0, 250.0};
    note.text = "NOTES";
    note.height = 0.0;
    note.style = style.id;
    const int id = AddNote(drawing_, Paper(), note);
    const auto graphics = Draw();
    const auto* label = Find(graphics, id, "NOTES");
    ASSERT_TRUE(label);
    EXPECT_DOUBLE_EQ(label->height, 5.0);
    EXPECT_EQ(label->font, "Times New Roman");
    EXPECT_TRUE(label->bold && label->italic);
    FindNote(Paper(), id)->height = 8.0;
    EXPECT_DOUBLE_EQ(Find(Draw(), id, "NOTES")->height, 8.0) << "Its own height counts more";
}

TEST_F(DrawingStylesTest, LayersChangeAndHideLines) {
    const int id = Width();
    const int other = Measured({0.0, 0.0}, {0.0, 40.0}, {-15.0, 20.0});
    auto& styles = drawing_.styles;
    styles.pens[Pen::Outline] = {Color{200, 0, 0}, 0.7, LinePattern::Dashed, true};
    const auto look = LookOf(styles, Pen::Outline, 0);
    EXPECT_DOUBLE_EQ(look.width, 0.7);
    EXPECT_EQ(look.pattern, StyleOf(Pen::Hidden).pattern);
    EXPECT_EQ(look.color, (Color{200, 0, 0}));
    EXPECT_EQ(LookOf(styles, Pen::Hidden, 0).width, StyleOf(Pen::Hidden).width);

    styles.layers.push_back({7, "For the shop", {Color{0, 0, 255}, 0.0, LinePattern::Usual, true}});
    Paper().layers[id] = 7;
    const auto shown = Draw();
    EXPECT_TRUE(std::all_of(shown.strokes.begin(), shown.strokes.end(), [&](const Stroke& each) { return (each.owner == id) == (each.layer == 7); }));
    EXPECT_TRUE(Find(shown, id, "80"));
    styles.layers[0].look.isShown = false;
    const auto hidden = Draw();
    EXPECT_FALSE(Find(hidden, id, "80"));
    EXPECT_EQ(LengthOf(hidden, id), 0.0);
    EXPECT_GT(LengthOf(hidden, other), 0.0);

    Remove(Paper(), id);
    EXPECT_TRUE(Paper().layers.empty());
}

TEST_F(DrawingStylesTest, DxfFilesHaveTheLayersAndFonts) {
    const int id = Width();
    drawing_.styles.pens[Pen::Outline].color = Color{255, 0, 0};
    drawing_.styles.layers = {{7, "For the shop", {Color{0, 0, 255}, 0.0, LinePattern::Dotted, true}}, {8, "for_the shop", {}}};
    drawing_.styles.dimensions[0].font = "Times New Roman";
    Paper().layers[id] = 7;
    const auto path = std::filesystem::temp_directory_path() / "spark3d-styles.dxf";
    ASSERT_TRUE(ExportDxf(Draw(), path).ok);
    const std::string text = ReadBack(path);
    std::filesystem::remove(path);
    EXPECT_NE(text.find("LAYER\n2\nVISIBLE\n70\n0\n62\n10\n"), std::string::npos) << "Red";
    EXPECT_NE(text.find("LAYER\n2\nFOR_THE_SHOP\n70\n0\n62\n170\n6\nDASHES_"), std::string::npos) << "Blue, with dots";
    EXPECT_NE(text.find("LAYER\n2\nFOR_THE_SHOP_2\n"), std::string::npos) << "No two layers with one name";
    EXPECT_NE(text.find("\nLINE\n8\nFOR_THE_SHOP\n6\nDASHES_"), std::string::npos);
    EXPECT_NE(text.find("times.ttf"), std::string::npos);
    EXPECT_NE(text.find("TEXT\n8\nFOR_THE_SHOP\n"), std::string::npos);
}

TEST_F(DrawingStylesTest, APartsListHasTheColumnsThatTheUserChose) {
    info_.parts = {{{"block"}, "P-1", "Block", "Steel", 0, {}, {{"description", "Base of the jig"}, {"mass", "0.5 kg"}}}};
    Table table{0, TableKind::Parts, TablePlace(Paper(), TableKind::Parts), 0, {}, {}};
    table.columns = {{"item"}, {"description"}, {"totalMass"}, {"qty", "PIECES"}};
    const int id = AddTable(drawing_, Paper(), table);
    const auto graphics = Draw();
    for (const char* text : {"ITEM", "DESCRIPTION", "TOTAL MASS", "PIECES", "Base of the jig", "1"}) {
        EXPECT_TRUE(Find(graphics, id, text)) << text;
    }
    EXPECT_FALSE(Find(graphics, id, "Block"));
    info_.parts[0].values["property:COATING"] = "Zinc";
    FindTable(Paper(), id)->columns = {{"item"}, {"property:COATING"}, {"property:VENDOR", "BOUGHT FROM"}};
    for (const char* text : {"COATING", "Zinc", "BOUGHT FROM"}) {
        EXPECT_TRUE(Find(Draw(), id, text)) << text;
    }
    FindTable(Paper(), id)->columns.clear();
    EXPECT_TRUE(Find(Draw(), id, "PART NO."));
}

TEST_F(DrawingStylesTest, ATableListsTheSizesOfThePart) {
    const int id = AddTable(drawing_, Paper(), {0, TableKind::Versions, TablePlace(Paper(), TableKind::Versions), 0, {}, {}});
    EXPECT_TRUE(Find(Draw(), id, "SIZE")) << "A part without sizes";
    info_.versions = {{"SIZE", "LENGTH"}, {"Small", "80"}, {"Large", "120"}};
    EXPECT_TRUE(Find(Draw(), id, "120"));
}

TEST_F(DrawingStylesTest, ATableListsThePiecesToCut) {
    const int id = AddTable(drawing_, Paper(), {0, TableKind::Cuts, TablePlace(Paper(), TableKind::Cuts), 0, {}, {}});
    EXPECT_TRUE(Find(Draw(), id, "LENGTH")) << "A part without a frame";
    info_.cuts = {{"SHS 60x60x4", 2, 860.0, std::array{45.0, 45.0}, 5.0}, {"Plate 120x120x10", 4, 0.0, std::nullopt, 1.13}};
    const auto graphics = Draw();
    for (const char* text : {"860", "45°", "10 kg", "Plate 120x120x10", "4.52 kg", "TOTAL", "1720", "14.52 kg"}) {
        EXPECT_TRUE(Find(graphics, id, text)) << text;
    }
    const auto read = Parse(Serialize(drawing_));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(FindTable(read.value.sheets[0], id)->kind, TableKind::Cuts);
}

TEST_F(DrawingStylesTest, BalloonsHaveSeveralShapes) {
    info_.parts = {{{"other"}, "P-1", "Other", "Steel"}, {{"block", "twin", "third"}, "P-2", "Block", "Steel"}};
    const int id = AddSymbol(drawing_, Paper(), {0, view_, {0.0, 0.0}, {120.0, 120.0}, Balloon{"block"}});
    for (const auto shape : {BalloonShape::Circle, BalloonShape::Split, BalloonShape::Hexagon, BalloonShape::Square, BalloonShape::Plain}) {
        std::get<Balloon>(FindSymbol(Paper(), id)->sign).shape = shape;
        const auto graphics = Draw();
        EXPECT_TRUE(Find(graphics, id, "2"));
        EXPECT_EQ(Find(graphics, id, "3") != nullptr, shape == BalloonShape::Split) << "How many there are";
        EXPECT_EQ(std::count_if(graphics.fills.begin(), graphics.fills.end(), [&](const Fill& each) { return each.owner == id; }), 1);
        EXPECT_GT(LengthOf(graphics, id), 10.0);
    }
}

TEST_F(DrawingStylesTest, SymbolsAreMadeFromWhatIsOnTheSheet) {
    AddSketch(drawing_, Paper(), {0, 0, SketchKind::Rectangle, {{30.0, 200.0}, {50.0, 210.0}}, SketchStyle::Thick});
    AddSketch(drawing_, Paper(), {0, 0, SketchKind::Line, {{30.0, 200.0}, {90.0, 210.0}}});
    Note note;
    note.at = {32.0, 203.0};
    note.text = "<PART>";
    note.height = 2.5;
    AddNote(drawing_, Paper(), note);
    EXPECT_FALSE(ShapeFrom(Paper(), {300.0, 20.0}, {310.0, 30.0}, drawing_.styles));
    auto shape = ShapeFrom(Paper(), {60.0, 220.0}, {25.0, 195.0}, drawing_.styles);
    ASSERT_TRUE(shape);
    EXPECT_EQ(shape->strokes.size(), 4U) << "The other line leaves the frame";
    ASSERT_EQ(shape->texts.size(), 1U);
    EXPECT_NEAR(shape->texts[0].at.u, 2.0, 1.0e-9);
    EXPECT_NEAR(shape->height, 10.0, 1.0e-9);

    const int own = AddOwnSymbol(drawing_, "Mark", *shape);
    OwnSign sign{own, 2.0, 90.0, true, {{"PART", "A7"}}};
    const int id = AddSymbol(drawing_, Paper(), {0, view_, {0.0, 0.0}, {100.0, 100.0}, sign});
    const auto graphics = Draw();
    ASSERT_TRUE(Find(graphics, id, "A7"));
    EXPECT_DOUBLE_EQ(Find(graphics, id, "A7")->height, 5.0);
    const auto area = std::find_if(graphics.areas.begin(), graphics.areas.end(), [&](const Area& each) { return each.owner == id; });
    ASSERT_NE(area, graphics.areas.end());
    EXPECT_NEAR(area->high.u - area->low.u, 20.0, 1.0e-6) << "It is turned";
    EXPECT_NEAR(area->high.v - area->low.v, 40.0, 1.0e-6);
    EXPECT_EQ(std::count_if(graphics.fills.begin(), graphics.fills.end(), [&](const Fill& each) { return each.owner == id; }), 1);

    drawing_.symbols.clear();
    EXPECT_EQ(Draw().lost, std::vector<int>{id});
}

TEST_F(DrawingStylesTest, NotesAndBalloonsStickToMagneticLines) {
    const auto place = [&](const Vec2& at) { return AddSymbol(drawing_, Paper(), {0, view_, {0.0, 0.0}, at, Balloon{"block"}}); };
    const int a = place({100.0, 252.0});
    const int b = place({130.0, 249.0});
    const int c = place({200.0, 251.0});
    const int line = AddMagnet(drawing_, Paper(), {0, {90.0, 250.0}, {210.0, 250.0}});
    EXPECT_EQ(MagnetAt(Paper(), {100.0, 252.0}, 3.0), line);
    EXPECT_EQ(MagnetAt(Paper(), {100.0, 256.0}, 3.0), 0);
    for (const int id : {a, b, c}) {
        StickTo(Paper(), id, line);
        EXPECT_NEAR(FindSymbol(Paper(), id)->at.v, 250.0, 1.0e-9);
    }
    EXPECT_NEAR(FindSymbol(Paper(), b)->at.u, 130.0, 1.0e-9);
    FindMagnet(Paper(), line)->isEven = true;
    PutOnMagnets(Paper());
    EXPECT_NEAR(FindSymbol(Paper(), a)->at.u, 90.0, 1.0e-9);
    EXPECT_NEAR(FindSymbol(Paper(), b)->at.u, 150.0, 1.0e-9);
    EXPECT_NEAR(FindSymbol(Paper(), c)->at.u, 210.0, 1.0e-9);

    MoveView(Paper(), view_, {5.0, 10.0});
    EXPECT_NEAR(FindMagnet(Paper(), line)->from.v, 260.0, 1.0e-9) << "It goes along";
    EXPECT_NEAR(FindSymbol(Paper(), b)->at.v, 260.0, 1.0e-9);

    const auto graphics = Draw();
    ASSERT_EQ(graphics.guides.size(), 1U);
    EXPECT_EQ(LengthOf(graphics, line), 0.0) << "It is not on the paper";
    Remove(Paper(), b);
    EXPECT_EQ(FindMagnet(Paper(), line)->items, (std::vector<int>{a, c}));
    Remove(Paper(), line);
    EXPECT_TRUE(Paper().magnets.empty());
    EXPECT_TRUE(FindSymbol(Paper(), a));
}

TEST_F(DrawingStylesTest, FilesKeepAllOfIt) {
    EXPECT_EQ(Serialize(drawing_).find("\"styles\""), std::string::npos) << "Older versions can read a drawing without styles";
    auto& styles = drawing_.styles;
    styles.pens[Pen::Center] = {Color{1, 2, 3}, 0.35, LinePattern::Phantom, false};
    styles.layers = {{9, "Mine", {std::nullopt, 0.0, LinePattern::Dotted, true}}};
    styles.dimensions.push_back({4, "Small", "Tahoma", 2.5, ArrowHead::Slash, 2.0, 0.5, 1.0, TextPlace::Above, 3, true});
    styles.texts.push_back({5, "Title", "Verdana", 7.0, true, false});
    styles.clearsTexts = false;
    const int id = Width();
    FindDimension(Paper(), id)->style = 4;
    Paper().layers[id] = 9;
    const int own = AddOwnSymbol(drawing_, "Mark", {10.0, 5.0, {{Line({0.0, 0.0}, {10.0, 5.0}), true}}, {{"<PART>", {1.0, 1.0}, 2.5}}});
    AddSymbol(drawing_, Paper(), {0, view_, {0.0, 0.0}, {100.0, 100.0}, OwnSign{own, 1.5, 30.0, false, {{"PART", "B"}}}});
    const int balloon = AddSymbol(drawing_, Paper(), {0, view_, {0.0, 0.0}, {100.0, 100.0}, Balloon{"block", BalloonShape::Hexagon}});
    AddMagnet(drawing_, Paper(), {0, {1.0, 2.0}, {3.0, 4.0}, true, {balloon}});
    Table table{0, TableKind::Parts, {}, 0, {}, {}};
    table.columns = {{"mass", "WEIGHT"}};
    AddTable(drawing_, Paper(), table);
    const std::string text = Serialize(drawing_);
    const auto read = Parse(text);
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(Serialize(read.value), text);
    EXPECT_EQ(read.value.styles, styles);
    EXPECT_EQ(read.value.sheets[0].tables[0].columns, table.columns);

    std::string damaged = text;
    damaged.replace(damaged.find("\"height\":2.5"), 12, "\"height\":1e9");
    EXPECT_FALSE(Parse(damaged).ok) << "Letters larger than any paper";
}

TEST_F(DrawingStylesTest, ATemplateBringsItsStyles) {
    drawing_.styles.dimensions[0].height = 2.5;
    drawing_.styles.texts.push_back({5, "Title", "Verdana", 7.0, true, false});
    Note note;
    note.at = {50.0, 250.0};
    note.text = "HEAD";
    note.style = 5;
    AddNote(drawing_, Paper(), note);
    AddOwnSymbol(drawing_, "Mark", {10.0, 5.0, {{Line({0.0, 0.0}, {10.0, 5.0}), true}}, {}});
    const Drawing from = MakeTemplate(drawing_, Paper());

    Drawing drawing = NewDrawing();
    drawing.styles.layers.push_back({5, "Mine", {}});
    UseTemplate(drawing, drawing.sheets[0], from, [](const Sheet&, const View&) { return Vec2{}; });
    EXPECT_DOUBLE_EQ(drawing.styles.dimensions[0].height, 2.5);
    ASSERT_EQ(drawing.styles.texts.size(), 2U);
    EXPECT_NE(drawing.styles.texts[1].id, 5) << "That number was taken";
    ASSERT_EQ(drawing.sheets[0].notes.size(), 1U);
    EXPECT_EQ(TextStyleOf(drawing.styles, drawing.sheets[0].notes[0].style).name, "Title");
    EXPECT_EQ(drawing.symbols.size(), 1U);
    UseTemplate(drawing, drawing.sheets[0], from, [](const Sheet&, const View&) { return Vec2{}; });
    EXPECT_EQ(drawing.symbols.size(), 1U) << "Once is enough";
}

} // namespace
