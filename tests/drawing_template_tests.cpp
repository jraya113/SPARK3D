#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/template.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

using namespace spark3d;
using namespace spark3d::drawing;

namespace {

/// A file in the folder for temporary files, which goes away with the test. Its name holds the name of
/// the test, because tests can run at the same time.
class TemporaryFile {
public:
    explicit TemporaryFile(const std::string& name)
        : path(std::filesystem::temp_directory_path() /
               (std::string("spark3d_") + ::testing::UnitTest::GetInstance()->current_test_info()->name() + "_" + name)) {}
    ~TemporaryFile() {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }
    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;
    const std::filesystem::path path;
};

kernel::Result<ReadTitleBlock> ReadDxf(const std::string& text) {
    const TemporaryFile file("block.dxf");
    std::ofstream(file.path, std::ios::binary) << text;
    return ReadTitleBlockDxf(file.path);
}

std::string Entities(const std::string& entities, const std::string& header = {}) {
    return "0\nSECTION\n2\nHEADER\n" + header + "0\nENDSEC\n0\nSECTION\n2\nENTITIES\n" + entities + "0\nENDSEC\n0\nEOF\n";
}

/// A box of 100 x 30 with its corner away from zero.
const std::string kBox = "0\nLWPOLYLINE\n8\n0\n90\n4\n70\n1\n10\n50\n20\n20\n10\n150\n20\n20\n10\n150\n20\n50\n10\n50\n20\n50\n";

const Label* Find(const SheetGraphics& graphics, const std::string& text) {
    const auto it = std::find_if(graphics.labels.begin(), graphics.labels.end(), [&](const Label& l) { return l.text == text; });
    return it == graphics.labels.end() ? nullptr : &*it;
}

std::shared_ptr<const OwnTitleBlock> Block(const std::string& entities) {
    auto read = ReadDxf(Entities(entities));
    EXPECT_TRUE(read) << read.error;
    return std::make_shared<const OwnTitleBlock>(std::move(read.value.block));
}

TEST(DrawingSheets, TheTitleBlockStandsInAnyCorner) {
    for (const auto corner : {BlockCorner::LowerRight, BlockCorner::LowerLeft, BlockCorner::UpperRight, BlockCorner::UpperLeft}) {
        for (const double width : {420.0, 210.0}) { // On the narrow sheet, the general notes do not fit beside the block.
            Drawing drawing = NewDrawing();
            Sheet& sheet = drawing.sheets[0];
            ResizeSheet(sheet, width, 297.0);
            const int parts = AddTable(drawing, sheet, {0, TableKind::Parts, TablePlace(sheet, TableKind::Parts), 0, {}, {}});
            const int revisions = AddTable(drawing, sheet, {0, TableKind::Revisions, TablePlace(sheet, TableKind::Revisions), 0, {}, {{"A", "First", "2026-01-01"}}});
            SetCorner(sheet, corner);
            const auto [low, high] = TitleBlockArea(sheet);
            const auto [from, to] = FreeArea(sheet);
            EXPECT_TRUE(to.v <= low.v + 1.0e-9 || from.v >= high.v - 1.0e-9);
            EXPECT_GT(to.v - from.v, 200.0);
            const auto graphics = Compose(drawing, 0, Model({}), {});
            for (const auto& label : graphics.labels) {
                EXPECT_TRUE(label.at.u > 5.0 && label.at.u < width - 5.0 && label.at.v > 5.0 && label.at.v < 292.0) << label.text;
            }
            ASSERT_EQ(graphics.areas.size(), 2U);
            for (const auto& area : graphics.areas) {
                EXPECT_TRUE(area.owner == parts || area.owner == revisions);
                EXPECT_GE(area.low.u, kFrameMargin - 1.0e-9);
                EXPECT_LE(area.high.u, width - kFrameMargin + 1.0e-9);
                EXPECT_GE(area.low.v, from.v - 1.0e-9) << "beside the title block, not on it";
                EXPECT_LE(area.high.v, to.v + 1.0e-9);
            }
            // A larger paper takes the tables along.
            ResizeSheet(sheet, width + 100.0, 420.0);
            EXPECT_NEAR(FindTable(sheet, parts)->at.u, TablePlace(sheet, TableKind::Parts).u, 1.0e-9);
            EXPECT_NEAR(FindTable(sheet, parts)->at.v, TablePlace(sheet, TableKind::Parts).v, 1.0e-9);
            EXPECT_NEAR(FindTable(sheet, revisions)->at.v, TablePlace(sheet, TableKind::Revisions).v, 1.0e-9);
        }
    }
}

TEST(DrawingSheets, SheetsHaveTheirOwnRevisionAndMayStayOutOfTheCount) {
    Drawing drawing = NewDrawing();
    drawing.titleBlock.revision = "B";
    AddSheet(drawing);
    AddSheet(drawing);
    drawing.sheets[1].isCounted = false;
    drawing.sheets[1].isPrinted = false;
    drawing.sheets[2].revision = "C";
    drawing.sheets[2].corner = BlockCorner::UpperLeft;
    const auto shows = [&](std::size_t index, const std::string& text) {
        const auto graphics = Compose(drawing, index, Model({}), {});
        return std::any_of(graphics.labels.begin(), graphics.labels.end(), [&](const auto& label) { return label.text == text; });
    };
    EXPECT_TRUE(shows(0, "1 / 2"));
    EXPECT_TRUE(shows(1, "- / 2"));
    EXPECT_TRUE(shows(2, "2 / 2"));
    EXPECT_EQ(RevisionOf(drawing, drawing.sheets[0]), "B");
    EXPECT_EQ(RevisionOf(drawing, drawing.sheets[2]), "C");

    const auto read = Parse(Serialize(drawing));
    ASSERT_TRUE(read) << read.error;
    EXPECT_FALSE(read.value.sheets[1].isCounted);
    EXPECT_FALSE(read.value.sheets[1].isPrinted);
    EXPECT_TRUE(read.value.sheets[0].isPrinted);
    EXPECT_EQ(read.value.sheets[2].revision, "C");
    EXPECT_EQ(read.value.sheets[2].corner, BlockCorner::UpperLeft);
    EXPECT_EQ(MakeTemplate(drawing, drawing.sheets[2]).sheets[0].corner, BlockCorner::UpperLeft);
    EXPECT_EQ(AddSheet(drawing).corner, BlockCorner::UpperLeft);
}

TEST(DrawingSheets, ALongTitleGetsSmallerBeforeItIsCutOff) {
    Drawing drawing = NewDrawing();
    const std::string title = "Frame of the camera airplane, left half";
    drawing.titleBlock.title = title;
    const auto graphics = Compose(drawing, 0, Model({}), {});
    const auto shown = std::find_if(graphics.labels.begin(), graphics.labels.end(), [&](const auto& label) { return label.text == title; });
    ASSERT_NE(shown, graphics.labels.end()) << "the whole title";
    EXPECT_LT(shown->height, 5.0);
    EXPECT_GE(shown->height, 2.5);
}

} // namespace

/// The texts of an empty sheet that stand between its two border lines.
std::vector<std::pair<std::string, Vec2>> ZoneTexts(const Drawing& drawing) {
    const SheetGraphics out = Compose(drawing, 0, Model({}), {});
    std::vector<std::pair<std::string, Vec2>> zones;
    for (const auto& label : out.labels) {
        const bool isInside = label.at.u > kFrameMargin && label.at.u < drawing.sheets[0].width - kFrameMargin &&
                              label.at.v > kFrameMargin && label.at.v < drawing.sheets[0].height - kFrameMargin;
        if (!isInside) {
            zones.emplace_back(label.text, label.at);
        }
    }
    return zones;
}

TEST(DrawingZones, CountAsTheStandardSays) {
    Drawing drawing = NewDrawing(); // A3
    drawing.standard = DimensionStandard::Iso;
    auto zones = ZoneTexts(drawing);
    ASSERT_EQ(zones.size(), 2U * 8U + 2U * 6U);
    EXPECT_EQ(zones.front().first, "1");
    EXPECT_LT(zones.front().second.u, 50.0) << "ISO counts from the left";
    const auto a = std::find_if(zones.begin(), zones.end(), [](const auto& zone) { return zone.first == "A"; });
    ASSERT_NE(a, zones.end());
    EXPECT_GT(a->second.v, 250.0) << "and from the top";

    drawing.standard = DimensionStandard::Asme;
    drawing.sheets[0].width = 863.6; // ANSI D
    drawing.sheets[0].height = 558.8;
    zones = ZoneTexts(drawing);
    ASSERT_EQ(zones.size(), 2U * 8U + 2U * 4U);
    EXPECT_EQ(zones.front().first, "8") << "ASME counts from the right";
}

TEST(DrawingZones, OlderDrawingsHaveNone) {
    Drawing drawing = NewDrawing();
    EXPECT_TRUE(Parse(Serialize(drawing)).value.zones);
    EXPECT_TRUE(MakeTemplate(drawing, drawing.sheets[0]).zones);
    std::string old = Serialize(drawing);
    const std::string field = "\"zones\":true";
    ASSERT_NE(old.find(field), std::string::npos);
    old.replace(old.find(field), field.size(), "\"other\":true");
    ASSERT_TRUE(Parse(old));
    EXPECT_FALSE(Parse(old).value.zones);
    drawing.zones = false;
    EXPECT_TRUE(ZoneTexts(drawing).empty());
}

TEST(TitleBlockDxf, TheStandardOneComesBackTheSame) {
    const TemporaryFile file("standard.dxf");
    ASSERT_TRUE(WriteTitleBlockDxf(nullptr, file.path));
    const auto read = ReadTitleBlockDxf(file.path);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.leftOut, 0);
    EXPECT_NEAR(read.value.block.width, 180.0, 1.0e-6);
    EXPECT_NEAR(read.value.block.height, 40.0, 1.0e-6);
    EXPECT_TRUE(ExtraFields(read.value.block).empty());

    // On a sheet it shows the same lines and texts, in the same places.
    Drawing drawing = NewDrawing();
    drawing.standard = DimensionStandard::Iso; // ASME adds a box beside the standard title block.
    drawing.titleBlock.title = "Cover plate";
    drawing.titleBlock.number = "P-7";
    const DocumentInfo info{"Part1", "Steel", "2026-01-02"};
    const Model model({});
    const auto standard = Compose(drawing, 0, model, info);
    SetTitleBlock(drawing, std::make_shared<const OwnTitleBlock>(read.value.block));
    const auto own = Compose(drawing, 0, model, info);
    ASSERT_EQ(own.labels.size(), standard.labels.size());
    EXPECT_EQ(own.strokes.size(), standard.strokes.size());
    for (const auto& label : standard.labels) {
        const auto* same = Find(own, label.text);
        ASSERT_NE(same, nullptr) << label.text;
        EXPECT_NEAR(same->height, label.height, 1.0e-5);
    }
    EXPECT_NEAR(Find(own, "Cover plate")->at.u, Find(standard, "Cover plate")->at.u, 1.0e-5);
    const auto thick = [](const SheetGraphics& g) { return std::count_if(g.strokes.begin(), g.strokes.end(), [](const Stroke& s) { return s.pen == Pen::Frame; }); };
    EXPECT_EQ(thick(own), thick(standard));
}

TEST(TitleBlockDxf, ReadsTextsOfEveryKind) {
    const auto read = ReadDxf(Entities(kBox + "0\nTEXT\n8\n0\n10\n0\n20\n0\n40\n3\n1\nDIA %%c5 %%p0.1\n72\n1\n11\n100\n21\n30\n"
                                              "0\nMTEXT\n10\n60\n20\n40\n40\n2\n71\n1\n1\n{\\fArial|b0;First\\PSecond}\n"
                                              "0\nATTDEF\n10\n70\n20\n25\n40\n2\n1\nusual\n2\nCOMPANY\n"
                                              "0\nTEXT\n10\n70\n20\n22\n40\n2\n1\n\\U+00C4 \xE9\n"
                                              "0\nHATCH\n8\n0\n"));
    ASSERT_TRUE(read) << read.error;
    const auto& texts = read.value.block.texts;
    ASSERT_EQ(texts.size(), 5U);
    EXPECT_EQ(texts[0].text, "DIA Ø5 ±0.1");
    EXPECT_EQ(texts[0].align, Align::Center);
    EXPECT_NEAR(texts[0].at.u, 50.0, 1.0e-9) << "Counted from the corner of the box";
    EXPECT_NEAR(texts[0].at.v, 10.0, 1.0e-9);
    EXPECT_EQ(texts[1].text, "First");
    EXPECT_NEAR(texts[1].at.v, 18.0, 1.0e-9) << "The place of an MTEXT is its upper edge";
    EXPECT_EQ(texts[2].text, "Second");
    EXPECT_LT(texts[2].at.v, texts[1].at.v);
    EXPECT_EQ(texts[3].text, "<COMPANY>");
    EXPECT_EQ(texts[4].text, "Ä é");
    EXPECT_EQ(read.value.leftOut, 1);
    EXPECT_EQ(ExtraFields(read.value.block), std::vector<std::string>{"COMPANY"});
}

TEST(TitleBlockDxf, ReadsInchesAndRoundCorners) {
    // A half circle to the right of a line, 2 inches high
    const auto read = ReadDxf(Entities("0\nPOLYLINE\n66\n1\n70\n1\n0\nVERTEX\n10\n0\n20\n0\n42\n1\n0\nVERTEX\n10\n0\n20\n2\n0\nSEQEND\n",
                                       "9\n$INSUNITS\n70\n1\n"));
    ASSERT_TRUE(read) << read.error;
    const auto& block = read.value.block;
    ASSERT_EQ(block.strokes.size(), 2U);
    EXPECT_NEAR(block.height, 50.8, 1.0e-6);
    EXPECT_NEAR(block.width, 25.4, 0.1);
    const auto& arc = block.strokes[0].curve;
    EXPECT_EQ(arc.kind, Curve::Kind::Arc);
    EXPECT_NEAR(arc.radius, 25.4, 1.0e-6);
    EXPECT_NEAR(arc.sweep, std::numbers::pi, 1.0e-9);
}

TEST(TitleBlockDxf, RefusesWhatItCannotUse) {
    EXPECT_FALSE(ReadTitleBlockDxf(std::filesystem::temp_directory_path() / "spark3d_no_such_file.dxf"));
    for (const std::string text : {"", "hello", "AutoCAD Binary DXF\r\n", "0\nSECTION\n2\nENTITIES\n0\nLINE\n10\nabc\n"}) {
        const auto read = ReadDxf(text);
        EXPECT_FALSE(read) << text;
        EXPECT_FALSE(read.error.empty());
    }
    EXPECT_FALSE(ReadDxf(Entities("0\nTEXT\n10\n0\n20\n0\n40\n3\n1\nonly text\n")));
}

TEST(OwnTitleBlock, ShowsValuesAndShortensLongOnes) {
    Drawing drawing = NewDrawing();
    SetTitleBlock(drawing, Block(kBox + "0\nLINE\n10\n90\n20\n20\n11\n90\n21\n50\n"
                                        "0\nTEXT\n10\n52\n20\n40\n40\n3\n1\n<TITLE>\n"
                                        "0\nTEXT\n10\n92\n20\n40\n40\n3\n1\nNo. <NUMBER>, <COMPANY>\n"
                                        "0\nTEXT\n10\n92\n20\n30\n40\n3\n1\na < b > c\n"));
    drawing.titleBlock.number = "7";
    drawing.titleBlock.more["COMPANY"] = "Example";
    const auto graphics = Compose(drawing, 0, Model({}), {"A very long name for a small field", {}, {}});
    EXPECT_NE(Find(graphics, "No. 7, Example"), nullptr);
    EXPECT_NE(Find(graphics, "a < b > c"), nullptr);
    const auto shortened = std::find_if(graphics.labels.begin(), graphics.labels.end(), [](const Label& l) { return l.text.ends_with("..."); });
    ASSERT_NE(shortened, graphics.labels.end());
    EXPECT_NEAR(shortened->height, 2.0, 1.0e-9) << "smaller first, then shorter";
    EXPECT_LE(TextWidth(shortened->text, shortened->height), 38.0);
    const auto area = TitleBlockArea(drawing.sheets[0]);
    EXPECT_NEAR(area[1].u - area[0].u, 100.0, 1.0e-9);
    EXPECT_NEAR(area[1].u, 410.0, 1.0e-9);
}

TEST(OwnTitleBlock, TheStandardOneIsUsedWhereItDoesNotFit) {
    Drawing drawing = NewDrawing();
    Sheet& sheet = drawing.sheets[0];
    AddTable(drawing, sheet, {0, TableKind::Parts, TablePlace(sheet, TableKind::Parts), 0, {}, {}});
    SetTitleBlock(drawing, Block("0\nLINE\n10\n0\n20\n0\n11\n300\n21\n50\n"));
    EXPECT_NE(BlockOf(sheet), nullptr);
    EXPECT_NEAR(sheet.tables[0].at.v, 60.0, 1.0e-9) << "The parts list stands on the title block";
    ResizeSheet(sheet, 210.0, 297.0);
    EXPECT_EQ(BlockOf(sheet), nullptr);
    EXPECT_NEAR(TitleBlockArea(sheet)[1].v, 50.0, 1.0e-9);
}

TEST(DrawingTemplate, KeepsTheSheetButNotWhoMadeIt) {
    Drawing drawing = NewDrawing();
    drawing.projection = Projection::FirstAngle;
    drawing.titleBlock = {"Title", "1", "Somebody", "B", "2026-01-01", {}, {{"CHECKED", "Somebody"}}};
    Sheet& sheet = drawing.sheets[0];
    ResizeSheet(sheet, 594.0, 420.0);
    SetTitleBlock(drawing, Block(kBox + "0\nARC\n10\n100\n20\n35\n40\n5\n50\n350\n51\n10\n"));
    AddNote(drawing, sheet, {0, 0, {20.0, 30.0}, "Break all edges", 3.5, {}});
    AddTable(drawing, sheet, {0, TableKind::Revisions, TablePlace(sheet, TableKind::Revisions), 0, {}, {{"A", "First", "2026-01-01"}}});
    View view;
    view.at = {100.0, 200.0};
    AddView(drawing, sheet, view);

    const TemporaryFile file("template.spark3dsheet");
    ASSERT_TRUE(WriteTemplate(MakeTemplate(drawing, sheet), file.path));
    const auto read = ReadTemplate(file.path);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(Serialize(read.value).find("Somebody"), std::string::npos);
    EXPECT_EQ(read.value.titleBlock.title, "");

    Drawing other = NewDrawing();
    Sheet& mine = other.sheets[0];
    AddView(other, mine, view);
    AddSheet(other);
    const auto center = [](const Sheet&, const View&) { return Vec2{0.0, 0.0}; };
    for (int i = 0; i < 2; ++i) { // The second time changes nothing more.
        UseTemplate(other, other.sheets[0], read.value, center);
        const Sheet& now = other.sheets[0];
        EXPECT_EQ(other.projection, Projection::FirstAngle);
        EXPECT_DOUBLE_EQ(now.width, 594.0);
        EXPECT_EQ(now.views.size(), 1U);
        ASSERT_EQ(now.notes.size(), 1U);
        EXPECT_EQ(now.notes[0].text, "Break all edges");
        ASSERT_EQ(now.tables.size(), 1U);
        EXPECT_TRUE(now.tables[0].revisions.empty());
        EXPECT_NE(BlockOf(now), nullptr);
        EXPECT_NE(BlockOf(other.sheets[1]), nullptr) << "All sheets have the same title block";
        EXPECT_DOUBLE_EQ(other.sheets[1].width, 420.0);
    }
    const auto again = Parse(Serialize(other));
    ASSERT_TRUE(again) << again.error;
    EXPECT_EQ(Serialize(again.value), Serialize(other));
}

TEST(DrawingTemplate, RefusesOtherFiles) {
    const TemporaryFile file("other.spark3dsheet");
    std::ofstream(file.path) << "{\"version\": 1}";
    EXPECT_FALSE(ReadTemplate(file.path));
    EXPECT_FALSE(ReadTemplate(file.path.parent_path() / "spark3d_no_such_file.spark3dsheet"));
}
