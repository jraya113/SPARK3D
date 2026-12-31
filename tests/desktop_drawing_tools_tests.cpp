// Commands of the Drawing tab that make several things at once, what the user draws on a sheet, and printing
#include "desktop_drawing_fixture.hpp"

#include "drawing_canvas.hpp"
#include "sketch_model_fixture.hpp"
#include "sheet_painter.hpp"

#include <QImage>
#include <QListWidget>
#include <QPainter>

namespace {

using spark3d::drawing::AnchorKind;
using spark3d::drawing::CenterKind;
using spark3d::drawing::SketchKind;
using spark3d::drawing::SketchStyle;
using spark3d::drawing::TableKind;

class DrawingToolsTest : public DesktopDrawingTest {
protected:
    bool Shows(const std::string& text) {
        const auto& labels = Canvas().Graphics().labels;
        return std::any_of(labels.begin(), labels.end(), [&](const auto& label) { return label.text == text; });
    }
    void AddHole(double diameter, double u, double v) {
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = session.ListBodies()[0].id;
        hole.targetFaceId = Face(hole.targetBodyId, up);
        hole.parameters = {{"diameter", diameter}, {"throughAll", 1}, {"offsetU", u}, {"offsetV", v}};
        const auto added = session.AddFeature(hole);
        ASSERT_TRUE(added.ok) << added.error;
        workspace.RefreshFromDocument();
    }
    std::size_t Count(DimensionKind kind) {
        const auto& all = TheSheet().dimensions;
        return static_cast<std::size_t>(std::count_if(all.begin(), all.end(), [&](const auto& d) { return d.kind == kind; }));
    }
};

TEST_F(DrawingToolsTest, SetsOfDimensionsAreClickedIntoPlace) {
    const int top = AddTopView();
    AddHole(8, 0, 0);
    const auto pick = [&]() {
        ClickAt(At(top, 0, 12));
        ClickAt(At(top, 34, 20)); // The hole, at its right side
        ClickAt(At(top, 60, 12));
        ClickAt(At(top, 30, -14));
    };
    Click(QStringLiteral("baselineDimensionButton"));
    pick();
    EXPECT_EQ(Count(DimensionKind::Horizontal), 2U) << status;
    EXPECT_TRUE(Shows("30") && Shows("60"));
    Run("edit.undo");
    EXPECT_TRUE(TheSheet().dimensions.empty()) << "all of them are one step";
    Click(QStringLiteral("chainDimensionButton"));
    pick();
    EXPECT_EQ(Count(DimensionKind::Horizontal), 2U) << status;
    EXPECT_FALSE(Shows("60"));
    Run("edit.undo");
    Click(QStringLiteral("ordinateDimensionButton"));
    pick();
    EXPECT_EQ(Count(DimensionKind::OrdinateX), 3U) << status;
    // A click on the same edge takes it back, and one edge alone gives nothing.
    ClickAt(At(top, 0, 12));
    ClickAt(At(top, 0, 12));
    ClickAt(At(top, 30, -14));
    EXPECT_NE(status.find("no edge"), std::string::npos) << status;
}

TEST_F(DrawingToolsTest, AutomaticDimensionsAreAddedOnceAndArranged) {
    AddFourViews({{"dimensions", 1}});
    EXPECT_EQ(TheSheet().views.size(), 4U);
    EXPECT_EQ(TheSheet().dimensions.size(), 3U) << "width, height and depth, each of them once";
    AddHole(8, 5, 5);
    ClickAndAccept(QStringLiteral("autoDimensionButton"));
    EXPECT_EQ(Count(DimensionKind::Diameter), 1U);
    const auto count = TheSheet().dimensions.size();
    EXPECT_EQ(count, 6U) << "the diameter and two places";
    ClickAndUse(QStringLiteral("autoDimensionButton"), [&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QLabel*>(QStringLiteral("panelMessage"))->text().isEmpty());
        panel.reject();
    });

    auto before = TheSheet().dimensions.front();
    const Vec2 text = ToSheet(*FindView(TheSheet(), before.view), before.textAt);
    Drag({text.u, text.v + 1}, {text.u + 7, text.v + 1});
    ClickAndAccept(QStringLiteral("arrangeDimensionsButton"), {{"clear", 1}});
    EXPECT_NEAR(TheSheet().dimensions.front().textAt.u, before.textAt.u, 1.0e-6);
    EXPECT_TRUE(TheSheet().dimensions.front().clear);
}

TEST_F(DrawingToolsTest, CirclesAreMeasuredInSeveralWays) {
    const int top = AddTopView();
    AddHole(10, 0, 0);
    Click(QStringLiteral("drawingDimensionButton"));
    ClickAt(At(top, 35, 20));
    ClickAt(At(top, 45, 30));
    ASSERT_EQ(Count(DimensionKind::Diameter), 1U) << status;
    const int size = TheSheet().dimensions[0].id;
    EXPECT_TRUE(Shows("Ø10"));
    Edit(size, {{"round", 1}, {"jog", 1}});
    EXPECT_TRUE(Shows("R5"));
    EXPECT_TRUE(TheSheet().dimensions[0].jog);
    Edit(size, {{"round", 2}});
    EXPECT_TRUE(Shows("31.42"));

    ClickAt(At(top, 0, 12));
    ClickAt(At(top, 35, 20));
    ClickAt(At(top, 15, -12));
    ASSERT_EQ(TheSheet().dimensions.size(), 2U) << status;
    EXPECT_TRUE(Shows("30"));
    const int distance = TheSheet().dimensions[1].id;
    Edit(distance, {{"end2", 1}});
    EXPECT_TRUE(Shows("25")) << "to the nearest side";
    Edit(distance, {{"end2", 2}});
    EXPECT_TRUE(Shows("35")) << "to the farthest side";
    EXPECT_EQ(TheSheet().dimensions[1].anchors[1].kind, AnchorKind::Farthest);
}

TEST_F(DrawingToolsTest, CenterLinesArePlacedByHand) {
    const int top = AddTopView();
    for (const auto& [u, v] : {std::pair{-10.0, -10.0}, std::pair{10.0, -10.0}, std::pair{10.0, 10.0}, std::pair{-10.0, 10.0}, std::pair{0.0, 25.0}}) {
        AddHole(4, u, v);
    }
    Click(QStringLiteral("centerMarkButton"));
    ClickAt(At(top, 22, 10));
    ASSERT_EQ(TheSheet().centers.size(), 1U) << status;
    Click(QStringLiteral("centerLineButton"));
    ClickAt(At(top, 30, 0));
    ClickAt(At(top, 30, 40));
    ASSERT_EQ(TheSheet().centers.size(), 2U) << status;
    EXPECT_EQ(TheSheet().centers[1].kind, CenterKind::Line);
    Click(QStringLiteral("holeCircleButton"));
    for (const auto& [u, v] : {std::pair{22.0, 10.0}, std::pair{42.0, 10.0}, std::pair{42.0, 30.0}, std::pair{57.0, 20.0}}) {
        ClickAt(At(top, u, v));
    }
    ClickAt(At(top, 30, -20));
    EXPECT_NE(status.find("circle"), std::string::npos) << status;
    EXPECT_EQ(TheSheet().centers.size(), 2U);
    QTest::keyClick(&Canvas(), Qt::Key_Escape);
    for (const auto& [u, v] : {std::pair{22.0, 10.0}, std::pair{42.0, 10.0}, std::pair{42.0, 30.0}}) {
        ClickAt(At(top, u, v));
    }
    QTest::keyClick(&Canvas(), Qt::Key_Return);
    ASSERT_EQ(TheSheet().centers.size(), 3U) << status;
    EXPECT_EQ(TheSheet().centers[2].kind, CenterKind::Pattern);
    EXPECT_TRUE(Canvas().Graphics().lost.empty());
}

TEST_F(DrawingToolsTest, LinesAndRevisionsAreDrawn) {
    const int top = AddTopView();
    Click(QStringLiteral("sheetLineButton"));
    ClickAt(At(top, 0.3, 0.3)); // Snaps to the corner
    ClickAt(At(top, 20, 0.5));  // Level
    ClickAt(At(top, 20, 15));
    QTest::keyClick(&Canvas(), Qt::Key_Return);
    ASSERT_EQ(TheSheet().sketches.size(), 1U) << status;
    const auto line = TheSheet().sketches[0];
    EXPECT_EQ(line.view, top);
    ASSERT_EQ(line.points.size(), 3U);
    EXPECT_NEAR(line.points[0].u, 0.0, 1.0e-9);
    EXPECT_NEAR(line.points[1].v, 0.0, 1.0e-9);
    Edit(line.id, {{"style", 2}});
    EXPECT_EQ(TheSheet().sketches[0].style, SketchStyle::Dashed);

    Click(QStringLiteral("sheetArcButton"));
    ClickAt({30, 150});
    ClickAt({50, 150});
    ClickAt({40, 160});
    ASSERT_EQ(TheSheet().sketches.size(), 2U) << status;
    EXPECT_EQ(TheSheet().sketches[1].kind, SketchKind::Arc);
    EXPECT_EQ(TheSheet().sketches[1].view, 0);
    EXPECT_NEAR(TheSheet().sketches[1].points[1].v, 160.0, 0.5) << "the end is the last point";

    Click(QStringLiteral("revisionCloudButton"));
    ClickAt({30, 100});
    ClickAt({60, 80});
    ASSERT_EQ(TheSheet().sketches.size(), 3U) << status;
    EXPECT_EQ(TheSheet().sketches[2].text, "A");
    Click(QStringLiteral("revisionMarkButton"));
    ClickAt({80, 100});
    ASSERT_EQ(TheSheet().sketches.size(), 4U) << status;
    WithPanel([&]() { emit Canvas().EditRequested(TheSheet().sketches[3].id); }, [&](QDialog& panel) {
        panel.findChild<QLineEdit*>(QStringLiteral("revision"))->setText(QStringLiteral("C"));
        Accept(panel);
    });
    EXPECT_TRUE(Shows("C"));
}

TEST_F(DrawingToolsTest, PicturesLoseWhatACameraStored) {
    QImage photo(3000, 1500, QImage::Format_RGB32);
    photo.fill(Qt::red);
    photo.setText(QStringLiteral("Author"), QStringLiteral("somebody"));
    const QString file = folder.filePath(QStringLiteral("photo.png"));
    ASSERT_TRUE(photo.save(file));
    PickFile(file);
    Click(QStringLiteral("insertPictureButton"));
    ASSERT_EQ(TheSheet().pictures.size(), 1U) << status << Error();
    const auto picture = TheSheet().pictures[0];
    EXPECT_NEAR(picture.width / picture.height, 2.0, 1.0e-3);
    const auto kept = QImage::fromData(QByteArray::fromBase64(QByteArray::fromStdString(*picture.data)));
    EXPECT_EQ(kept.width(), 2000);
    EXPECT_TRUE(kept.textKeys().isEmpty());
    EXPECT_FALSE(QByteArray::fromBase64(QByteArray::fromStdString(*picture.data)).contains("somebody"));
    Edit(picture.id, {{"width", 50}});
    EXPECT_NEAR(TheSheet().pictures[0].height, 25.0, 1.0e-6);
    EXPECT_NEAR(TheSheet().pictures[0].at.v + 25.0, picture.at.v + picture.height, 1.0e-6);
}

TEST_F(DrawingToolsTest, OwnTablesAreFilledIn) {
    const QString file = folder.filePath(QStringLiteral("table.csv"));
    QFile csv(file);
    ASSERT_TRUE(csv.open(QIODevice::WriteOnly));
    csv.write("Step,Tool\nDrill,8 mm\nDeburr\n");
    csv.close();
    ClickAndUse(QStringLiteral("customTableButton"), [&](QDialog& panel) {
        PickFile(file);
        panel.findChild<QPushButton*>(QStringLiteral("readTable"))->click();
        auto* cells = panel.findChild<QTableWidget*>(QStringLiteral("cells"));
        EXPECT_EQ(cells->rowCount(), 3);
        EXPECT_EQ(cells->columnCount(), 2);
        panel.findChild<QPushButton*>(QStringLiteral("addRow"))->click();
        cells->setItem(3, 0, new QTableWidgetItem(QStringLiteral("Paint")));
        Accept(panel);
    });
    ASSERT_EQ(TheSheet().tables.size(), 1U) << status;
    EXPECT_EQ(TheSheet().tables[0].cells.size(), 4U);
    EXPECT_TRUE(Shows("8 mm") && Shows("Paint"));
    WithPanel([&]() { emit Canvas().EditRequested(TheSheet().tables[0].id); }, [&](QDialog& panel) {
        panel.findChild<QPushButton*>(QStringLiteral("removeRow"))->click();
        Accept(panel);
    });
    EXPECT_EQ(TheSheet().tables[0].cells.size(), 3U);
    const auto area = Canvas().Graphics().areas.front();
    bool isOpened = false;
    WithPanel([&]() { DoubleClickAt({0.5 * (area.low.u + area.high.u), 0.5 * (area.low.v + area.high.v)}); }, [&](QDialog& panel) {
        isOpened = panel.findChild<QTableWidget*>(QStringLiteral("cells")) != nullptr;
        panel.reject(); });
    EXPECT_TRUE(isOpened) << "a double-click on the table opens it";
}

TEST_F(DrawingToolsTest, FlatPatternHasItsBends) {
    ClickAndUse(QStringLiteral("baseViewsButton"), [](QDialog& panel) { panel.reject(); });
    Click(QStringLiteral("flatViewButton"));
    EXPECT_NE(Error().find("sheet metal"), std::string::npos) << Error();
    Click(QStringLiteral("bendTableButton"));
    EXPECT_NE(Error().find("Flat Pattern"), std::string::npos) << Error();

    AddSheet(50, 100);
    const auto sheet = LastBody();
    std::string edge;
    for (const auto& each : session.ListEdges(sheet)) { // Of the upper face, at one end
        if (each.info.midpoint.z > 1.5 && std::abs(each.info.length - 50.0) < 1.0e-6) {
            edge = each.id;
        }
    }
    ASSERT_FALSE(edge.empty());
    Select(edge);
    ClickAndAccept(QStringLiteral("sheetFlangeButton"));
    ASSERT_TRUE(Error().empty()) << Error();
    ClickAndAccept(QStringLiteral("flatViewButton"));
    ASSERT_EQ(TheSheet().views.size(), 1U) << Error();
    EXPECT_EQ(TheSheet().views[0].flat, sheet);
    EXPECT_EQ(TheSheet().dimensions.size(), 2U);
    ASSERT_EQ(TheSheet().tables.size(), 1U);
    EXPECT_EQ(TheSheet().tables[0].kind, TableKind::Bends);
    EXPECT_TRUE(Shows("B1") && Shows("90°"));
    Click(QStringLiteral("projectedViewButton"));
    const auto geometry = Canvas().CurrentModel().Geometry(TheSheet(), TheSheet().views[0]);
    ClickAt(ToSheet(TheSheet().views[0], geometry->Center()));
    EXPECT_NE(status.find("flat pattern"), std::string::npos) << status;
}

TEST_F(DrawingToolsTest, NotesNameBendsAndPunches) {
    AddSheet(50, 100);
    const auto sheet = LastBody();
    const auto [x, y, z] = session.ListFeatures().back().origin;
    FeatureNode places;
    places.type = FeatureType::Sketch;
    places.sketch = std::make_shared<const spark3d::document::SketchData>(spark3d::tests::Drawing().Mark({x + 20, y + 15}).Mark({x + 20, y + 35}).Data());
    places.parameters = {{"plane", static_cast<double>(spark3d::document::StandardPlane::XY)}, {"offset", z + 2.0}};
    const auto added = session.AddFeature(places);
    ASSERT_TRUE(added.ok) << added.error;
    workspace.RefreshFromDocument();
    Select(Face(sheet, {0, 0, 1}));
    ClickAndAccept(QStringLiteral("sheetPunchButton"), {{"kind", 0}, {"length", 9}});
    ASSERT_TRUE(Error().empty()) << Error();
    std::string edge;
    for (const auto& each : session.ListEdges(sheet)) {
        if (each.info.midpoint.z > 1.5 && std::abs(each.info.length - 50.0) < 1.0e-6) {
            edge = each.id;
        }
    }
    ASSERT_FALSE(edge.empty());
    Select(edge);
    ClickAndAccept(QStringLiteral("sheetFlangeButton"));
    ClickAndAccept(QStringLiteral("flatViewButton"));
    const int view = TheSheet().views.back().id;
    const auto flat = Canvas().CurrentModel().Geometry(TheSheet(), TheSheet().views.back());
    ASSERT_EQ(flat->punches.size(), 1U);
    ASSERT_EQ(flat->punches[0].places.size(), 2U);
    const Vec2 place = flat->punches[0].places[0];
    const auto line = flat->bends.at(0).lines.at(0);

    Click(QStringLiteral("punchNoteButton"));
    ClickAt(At(view, 0.5 * (line.first.u + line.second.u), 0.5 * (line.first.v + line.second.v)));
    EXPECT_NE(status.find("No punch"), std::string::npos) << status;
    ClickAt(At(view, place.u + 4.5, place.v));
    ClickAt({30, 180});
    Click(QStringLiteral("bendNoteButton"));
    ClickAt(At(view, line.first.u + 0.3 * (line.second.u - line.first.u), line.first.v + 0.3 * (line.second.v - line.first.v)));
    ClickAt({30, 200});
    ASSERT_EQ(TheSheet().notes.size(), 2U) << status;
    EXPECT_TRUE(Shows("2X \u00d89"));
    EXPECT_EQ(TheSheet().notes[1].kind, spark3d::drawing::NoteKind::Bend);
}

TEST_F(DrawingToolsTest, BalloonsAreAddedAlignedAndNumbered) {
    AddBox(20, 20, 20, {80, 0, 0});
    AddBox(20, 20, 30, {80, 40, 0});
    AddTopView();
    Click(QStringLiteral("autoBalloonButton"));
    ASSERT_EQ(TheSheet().symbols.size(), 3U) << status << Error();
    Click(QStringLiteral("autoBalloonButton"));
    EXPECT_EQ(TheSheet().symbols.size(), 3U) << "each part has one";
    ClickAndAccept(QStringLiteral("alignBalloonsButton"), {{"side", 1}, {"numbers", 1}});
    for (const auto& symbol : TheSheet().symbols) {
        EXPECT_DOUBLE_EQ(symbol.at.v, TheSheet().symbols[0].at.v);
    }
    EXPECT_TRUE(Shows("1") && Shows("2") && Shows("3"));
}

TEST_F(DrawingToolsTest, ShadedViewsHavePictures) {
    AddFourViews({{"shaded", 1}});
    EXPECT_EQ(Canvas().Graphics().pictures.size(), 4U);
    const auto sheet = Canvas().Graphics();
    QImage page(420, 297, QImage::Format_RGB32);
    page.fill(Qt::white);
    {
        QPainter painter(&page);
        spark3d::ui::desktop::PaintSheet(painter, sheet, {});
    }
    const auto& area = sheet.pictures[0];
    const QColor middle = page.pixelColor(static_cast<int>(0.5 * (area.low.u + area.high.u)), static_cast<int>(297.0 - 0.5 * (area.low.v + area.high.v)));
    EXPECT_NE(middle, QColor(Qt::white));
    const QByteArray dxf = Export(QStringLiteral("exportDrawingDxfButton"), QStringLiteral("shaded.dxf"));
    EXPECT_NE(status.find("without the pictures"), std::string::npos) << status;
}

TEST_F(DrawingToolsTest, PrintsOpenDocumentsAndFilesTogether) {
    AddTopView();
    const QString file = folder.filePath(QStringLiteral("saved.SPARK"));
    QTimer::singleShot(0, [&]() {
        auto* save = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(save, nullptr);
        NameFile(*save, file);
        static_cast<QDialog*>(save)->accept();
    });
    Run("file.save");
    ASSERT_TRUE(QFile::exists(file)) << status << Error();
    // The document on the screen goes on with two sheets, and the file has one.
    Click(QStringLiteral("newSheetButton"));
    AddFourViews();
    ASSERT_EQ(TheSheet().views.size(), 4U);
    const auto content = session.ContentId();

    const QString all = folder.filePath(QStringLiteral("all.pdf"));
    ClickAndUse(QStringLiteral("printDrawingsButton"), [&](QDialog& panel) {
        PickFile(file);
        panel.findChild<QPushButton*>(QStringLiteral("addFiles"))->click();
        EXPECT_EQ(panel.findChild<QListWidget*>(QStringLiteral("documents"))->count(), 2);
        PickFile(all);
        Accept(panel, {{"target", 1}});
    });
    QFile pdf(all);
    ASSERT_TRUE(pdf.open(QIODevice::ReadOnly)) << status << Error();
    EXPECT_TRUE(pdf.readAll().contains("/Count 3"));
    EXPECT_EQ(session.ContentId(), content) << "the document on the screen is untouched";
    EXPECT_EQ(TheSheet().views.size(), 4U);
    EXPECT_TRUE(Error().empty()) << Error();
}

TEST(SheetPainterTest, LargeSheetsAreReducedToThePaper) {
    spark3d::drawing::SheetGraphics sheet;
    sheet.width = 210.0;
    sheet.height = 297.0;
    const QRectF paper(0, 0, 210, 297);
    const QRectF printable(5, 5, 200, 287);
    EXPECT_TRUE(spark3d::ui::desktop::OnPaper(sheet, paper, printable).isIdentity());
    sheet.width = 420.0;
    sheet.height = 594.0;
    const auto place = spark3d::ui::desktop::OnPaper(sheet, paper, printable);
    EXPECT_TRUE(printable.adjusted(-0.01, -0.01, 0.01, 0.01).contains(place.mapRect(QRectF(0, 0, 420, 594))));
    EXPECT_NEAR(place.m11(), 200.0 / 420.0, 1.0e-9);
}

} // namespace
