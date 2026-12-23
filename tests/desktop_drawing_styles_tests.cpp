// Styles, layers, own symbols, magnetic lines and what the user chooses about lists and balloons, on the sheet.

#include "desktop_drawing_fixture.hpp"

#include "sheet_painter.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/project_properties.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <variant>
#include <vector>

namespace {

using namespace spark3d::drawing;

class DrawingStylesOnSheetTest : public DesktopDrawingTest {
protected:
    DrawingStylesOnSheetTest() { Canvas().resize(1200, 850); }

    bool Shows(const std::string& text) {
        const auto& labels = Canvas().Graphics().labels;
        return std::any_of(labels.begin(), labels.end(), [&](const auto& label) { return label.text == text; });
    }
    const Label& LabelOf(int owner) {
        const auto& labels = Canvas().Graphics().labels;
        const auto it = std::find_if(labels.begin(), labels.end(), [&](const auto& label) { return label.owner == owner; });
        EXPECT_NE(it, labels.end());
        return *it;
    }
    int AddWidth(int top) {
        Click(QStringLiteral("drawingDimensionButton"));
        ClickAt(At(top, 25, 0));
        ClickAt(At(top, 30, -15));
        Canvas().SetTool(DrawingCanvas::Tool::Select);
        EXPECT_EQ(TheSheet().dimensions.size(), 1U) << status;
        return TheSheet().dimensions.back().id;
    }
    int Write(const Vec2& at, const QString& text) {
        Click(QStringLiteral("drawingTextButton"));
        WithPanel([&]() { ClickAt(at); QApplication::processEvents(); },
                  [&](QDialog& panel) {
                      panel.findChild<QPlainTextEdit*>(QStringLiteral("text"))->setPlainText(text);
                      Accept(panel);
                  });
        return TheSheet().notes.back().id;
    }
    static void Press(QDialog& panel, const char* button) { panel.findChild<QPushButton*>(QString::fromLatin1(button))->click(); }
    static void Name(QDialog& panel, const QString& name) { panel.findChild<QLineEdit*>(QStringLiteral("name"))->setText(name); }
    const Styles& TheStyles() { return Canvas().Graphics().styles; }
    /// Whether the sheet has a dot of this color, when it is painted as on paper.
    bool HasColor(const QColor& color) {
        QImage image(1600, 1200, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        painter.scale(1600.0 / Canvas().Graphics().width, 1200.0 / Canvas().Graphics().height);
        spark3d::ui::desktop::PaintSheet(painter, Canvas().Graphics(), {});
        painter.end();
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (image.pixelColor(x, y) == color) {
                    return true;
                }
            }
        }
        return false;
    }
};

TEST_F(DrawingStylesOnSheetTest, AStyleOfDimensionsIsMadeAndGiven) {
    const int id = AddWidth(AddTopView());
    EXPECT_DOUBLE_EQ(LabelOf(id).height, 3.5);
    ClickAndUse(QStringLiteral("drawingStylesButton"), [&](QDialog& panel) {
        Accept(panel, {{"height", 5.0}, {"decimals", 1}});
    });
    EXPECT_DOUBLE_EQ(LabelOf(id).height, 5.0) << "What has no style of its own follows at once";

    ClickAndUse(QStringLiteral("drawingStylesButton"), [&](QDialog& panel) {
        Press(panel, "newStyle");
        Name(panel, QStringLiteral("Large"));
        Accept(panel, {{"height", 8.0}, {"head", 1}, {"decimals", 3}, {"otherUnit", 1}});
    });
    ASSERT_EQ(TheStyles().dimensions.size(), 2U) << refusal;
    EXPECT_EQ(TheStyles().dimensions[1].name, "Large");
    EXPECT_DOUBLE_EQ(TheStyles().dimensions[0].height, 5.0) << "The first one stays as it was";
    EXPECT_DOUBLE_EQ(TheStyles().dimensions[1].height, 8.0);
    EXPECT_DOUBLE_EQ(LabelOf(id).height, 5.0);

    Edit(id, {{"style", 1}});
    EXPECT_EQ(TheSheet().dimensions[0].style, TheStyles().dimensions[1].id);
    EXPECT_EQ(TheSheet().dimensions[0].decimals, 3) << "The decimals come with the style";
    EXPECT_DOUBLE_EQ(LabelOf(id).height, 8.0);

    // Without the style it looks as usual again.
    ClickAndUse(QStringLiteral("drawingStylesButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("which"))->setCurrentIndex(1);
        Press(panel, "deleteStyle");
        Accept(panel);
    });
    EXPECT_EQ(TheStyles().dimensions.size(), 1U);
    EXPECT_EQ(TheSheet().dimensions[0].style, 0);
    Run("edit.undo");
    EXPECT_EQ(TheStyles().dimensions.size(), 2U);
    EXPECT_NE(TheSheet().dimensions[0].style, 0);
}

TEST_F(DrawingStylesOnSheetTest, ANameIsNeededAndTakenOnce) {
    AddTopView();
    ClickAndUse(QStringLiteral("drawingStylesButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("kind"))->setCurrentIndex(1);
        Press(panel, "newStyle");
        Name(panel, QStringLiteral("Standard"));
        Accept(panel);
    });
    EXPECT_EQ(TheStyles().texts.size(), 1U) << "refused";
}

TEST_F(DrawingStylesOnSheetTest, TextsFollowTheirStyle) {
    AddTopView();
    const int note = Write({40, 40}, QStringLiteral("Deburr"));
    ASSERT_DOUBLE_EQ(LabelOf(note).height, 3.5);
    ClickAndUse(QStringLiteral("drawingStylesButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("kind"))->setCurrentIndex(1);
        Accept(panel, {{"font", 7}, {"height", 6.0}, {"italic", 1}});
    });
    EXPECT_DOUBLE_EQ(LabelOf(note).height, 6.0);
    EXPECT_EQ(LabelOf(note).font, "Times New Roman");
    EXPECT_TRUE(LabelOf(note).italic);
    ClickAndUse(QStringLiteral("drawingStylesButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("kind"))->setCurrentIndex(1);
        Press(panel, "newStyle");
        Name(panel, QStringLiteral("Small"));
        Accept(panel, {{"height", 2.0}});
    });
    RightClick({42, 41}, QStringLiteral("Small"));
    EXPECT_DOUBLE_EQ(LabelOf(note).height, 2.0) << offered.join(QLatin1Char(' ')).toStdString();
    // A height of its own counts more, and the panel shows it.
    Edit(note, {{"height", 9.0}});
    EXPECT_DOUBLE_EQ(LabelOf(note).height, 9.0);
    EXPECT_DOUBLE_EQ(TheSheet().notes[0].height, 9.0);
}

TEST_F(DrawingStylesOnSheetTest, KindsOfLinesGetAColorAndCanBeHidden) {
    AddTopView();
    const QColor red(200, 0, 0);
    EXPECT_FALSE(HasColor(red));
    const auto outlines = [&]() {
        const auto& all = Canvas().Graphics().strokes;
        return std::count_if(all.begin(), all.end(), [](const auto& each) { return each.pen == Pen::Outline; });
    };
    const auto before = outlines();
    ASSERT_GT(before, 0);
    ClickAndAccept(QStringLiteral("drawingLayersButton"), {{"color", 3}, {"width", 7}});
    EXPECT_TRUE(HasColor(red));
    EXPECT_EQ(TheStyles().pens.size(), 1U) << "Only what is not as usual is kept";
    EXPECT_DOUBLE_EQ(LookOf(TheStyles(), Pen::Outline, 0).width, 1.0);
    ClickAndAccept(QStringLiteral("drawingLayersButton"), {{"shown", 0}});
    EXPECT_FALSE(HasColor(red));
    EXPECT_FALSE(LookOf(TheStyles(), Pen::Outline, 0).isShown);
    ClickAndAccept(QStringLiteral("drawingLayersButton"), {{"shown", 1}, {"color", 0}, {"width", 0}});
    EXPECT_TRUE(TheStyles().pens.empty());
    EXPECT_EQ(outlines(), before);
}

TEST_F(DrawingStylesOnSheetTest, ThingsGoOnALayerWithARightClick) {
    AddTopView();
    const int note = Write({40, 40}, QStringLiteral("For the shop only"));
    QTimer::singleShot(200, &workspace, [&]() { // After the menu
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        Name(*panel, QStringLiteral("Shop"));
        Accept(*panel, {{"color", 5}});
    });
    RightClick({42, 41}, QStringLiteral("New Layer..."));
    ASSERT_EQ(TheStyles().layers.size(), 1U) << refusal;
    EXPECT_EQ(TheStyles().layers[0].name, "Shop");
    EXPECT_EQ(LabelOf(note).layer, TheStyles().layers[0].id);
    EXPECT_TRUE(HasColor(QColor(0, 128, 0)));
    ClickAndUse(QStringLiteral("drawingLayersButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("which"))->setCurrentIndex(9);
        Accept(panel, {{"shown", 0}});
    });
    EXPECT_FALSE(Shows("For the shop only"));
    Run("edit.undo");
    RightClick({42, 41}, QStringLiteral("As usual"));
    EXPECT_EQ(LabelOf(note).layer, 0);
}

TEST_F(DrawingStylesOnSheetTest, NotesAndBalloonsStickToAMagneticLine) {
    const int top = AddTopView();
    const int note = Write({40, 40}, QStringLiteral("One"));
    Click(QStringLiteral("magneticLineButton"));
    ClickAt({30, 60});
    ClickAt({130, 60.5}); // Nearly level becomes level.
    ASSERT_EQ(TheSheet().magnets.size(), 1U) << status;
    EXPECT_DOUBLE_EQ(TheSheet().magnets[0].to.v, 60.0);
    EXPECT_TRUE(TheSheet().magnets[0].items.empty());
    Canvas().SetTool(DrawingCanvas::Tool::Select);

    Drag({42, 41}, {52, 60.5});
    EXPECT_DOUBLE_EQ(TheSheet().notes[0].at.v, 60.0) << "It sticks";
    EXPECT_NEAR(TheSheet().notes[0].at.u, 50.0, 0.5);
    Click(QStringLiteral("balloonButton"));
    ClickAt(At(top, 25, 0));
    ClickAt({100, 58});
    ASSERT_EQ(TheSheet().symbols.size(), 1U) << status;
    EXPECT_DOUBLE_EQ(TheSheet().symbols[0].at.v, 60.0);
    Canvas().SetTool(DrawingCanvas::Tool::Select);

    const int line = TheSheet().magnets[0].id;
    Edit(line, {{"even", 1}});
    EXPECT_NEAR(TheSheet().notes[0].at.u, 30.0, 1.0e-6);
    EXPECT_NEAR(TheSheet().symbols[0].at.u, 130.0, 1.0e-6);

    // They go along with the line, and one that is dragged away is free.
    Drag({80, 60}, {80, 70});
    EXPECT_NEAR(TheSheet().magnets[0].from.v, 70.0, 0.01);
    EXPECT_NEAR(TheSheet().notes[0].at.v, 70.0, 0.01);
    Drag({32, 71}, {32, 31});
    EXPECT_NEAR(TheSheet().notes[0].at.v, 30.0, 0.5);
    EXPECT_EQ(TheSheet().magnets[0].items.size(), 1U);
    Drag({60, 70}, {60, 90}); // The balloon is in the middle now.
    EXPECT_NEAR(FindNote(TheSheet(), note)->at.v, 30.0, 0.5);
    ClickAt({50, 90});
    EXPECT_EQ(Canvas().Selected(), line);
    Canvas().DeleteSelected();
    EXPECT_TRUE(TheSheet().magnets.empty());
    EXPECT_EQ(TheSheet().symbols.size(), 1U);
}

TEST_F(DrawingStylesOnSheetTest, BalloonsHaveOtherShapes) {
    AddBox(10, 10, 10, {80, 0, 0});
    ClickAndAccept(QStringLiteral("baseViewsButton"), {{"orientation", 4}, {"scale", 6}});
    Click(QStringLiteral("autoBalloonButton"));
    ASSERT_EQ(TheSheet().symbols.size(), 2U) << status;
    const auto shape = [&](std::size_t i) { return std::get<Balloon>(TheSheet().symbols[i].sign).shape; };
    Edit(TheSheet().symbols[0].id, {{"shape", 2}});
    EXPECT_EQ(shape(0), BalloonShape::Hexagon);
    EXPECT_EQ(shape(1), BalloonShape::Circle);
    Edit(TheSheet().symbols[0].id, {{"shape", 1}, {"all", 1}});
    EXPECT_EQ(shape(0), BalloonShape::Split);
    EXPECT_EQ(shape(1), BalloonShape::Split);
    Canvas().SelectItem(TheSheet().symbols[1].id);
    Canvas().DeleteSelected();
    Click(QStringLiteral("autoBalloonButton"));
    ASSERT_EQ(TheSheet().symbols.size(), 2U);
    EXPECT_EQ(shape(1), BalloonShape::Split) << "New ones are the same";
}

TEST_F(DrawingStylesOnSheetTest, ColumnsOfAPartsListAreChosen) {
    AddTopView();
    Click(QStringLiteral("partsListButton"));
    ASSERT_EQ(TheSheet().tables.size(), 1U);
    EXPECT_FALSE(Shows("MASS"));
    const int id = TheSheet().tables[0].id;
    const auto open = [&]() { emit Canvas().EditRequested(id); };
    const auto rowOf = [](QListWidget& list, const QString& key) {
        for (int i = 0; i < list.count(); ++i) {
            if (list.item(i)->data(Qt::UserRole).toString() == key) {
                return i;
            }
        }
        return -1;
    };
    WithPanel(open, [&](QDialog& panel) {
        auto& list = *panel.findChild<QListWidget*>(QStringLiteral("columns"));
        list.item(rowOf(list, QStringLiteral("mass")))->setCheckState(Qt::Checked);
        list.item(rowOf(list, QStringLiteral("qty")))->setCheckState(Qt::Unchecked);
        list.setCurrentRow(rowOf(list, QStringLiteral("name")));
        auto* heading = panel.findChild<QLineEdit*>(QStringLiteral("title"));
        EXPECT_EQ(heading->text(), QStringLiteral("NAME"));
        heading->setText(QStringLiteral("PART"));
        emit heading->textEdited(heading->text());
        Press(panel, "moveLeft");
        Accept(panel);
    });
    EXPECT_TRUE(Shows("MASS"));
    EXPECT_TRUE(Shows("PART"));
    EXPECT_FALSE(Shows("QTY"));
    std::vector<std::string> keys;
    for (const auto& column : TheSheet().tables[0].columns) {
        keys.push_back(column.key);
    }
    const auto place = [&](const std::string& key) { return std::find(keys.begin(), keys.end(), key) - keys.begin(); };
    EXPECT_LT(place("name"), place("number"));
    EXPECT_EQ(place("mass"), static_cast<std::ptrdiff_t>(keys.size()) - 1);
    // None at all is refused.
    WithPanel(open, [&](QDialog& panel) {
        auto& list = *panel.findChild<QListWidget*>(QStringLiteral("columns"));
        for (int i = 0; i < list.count(); ++i) {
            list.item(i)->setCheckState(Qt::Unchecked);
        }
        Accept(panel);
    });
    EXPECT_EQ(TheSheet().tables[0].columns.size(), keys.size());
}

TEST_F(DrawingStylesOnSheetTest, PropertiesOfPartsAreColumnsOfTheList) {
    spark3d::document::DocumentSession part;
    spark3d::document::FeatureNode bar;
    bar.type = spark3d::document::FeatureType::Box;
    bar.parameters = {{"dx", 80}, {"dy", 10}, {"dz", 5}};
    ASSERT_TRUE(part.AddFeature(bar).ok);
    spark3d::document::ProjectProperties properties;
    properties.description = "Rail";
    properties.vendor = "Acme";
    properties.own = {{"Coating", "Zinc"}};
    ASSERT_TRUE(spark3d::document::StoreProjectProperties(part, properties).ok);
    const auto file = folder.filePath(QStringLiteral("rail.spark3d"));
    ASSERT_TRUE(spark3d::document::SaveDocument(part.ExportState(), file.toStdString()).ok);
    spark3d::document::ComponentLibrary library;
    spark3d::document::FeatureNode placed;
    placed.type = spark3d::document::FeatureType::Component;
    placed.plane.origin = {0.0, 80.0, 0.0};
    placed.componentFile = spark3d::document::ComponentFileName(file.toStdString());
    placed.component = library.Load(placed.componentFile);
    ASSERT_TRUE(session.AddFeature(placed).ok);
    workspace.RefreshFromDocument();

    AddTopView();
    Click(QStringLiteral("partsListButton"));
    ASSERT_EQ(TheSheet().tables.size(), 1U);
    WithPanel([&]() { emit Canvas().EditRequested(TheSheet().tables[0].id); },
              [&](QDialog& panel) {
                  auto& list = *panel.findChild<QListWidget*>(QStringLiteral("columns"));
                  std::map<QString, QListWidgetItem*> rows;
                  for (int i = 0; i < list.count(); ++i) {
                      EXPECT_TRUE(rows.emplace(list.item(i)->data(Qt::UserRole).toString(), list.item(i)).second) << "Twice";
                  }
                  EXPECT_FALSE(rows.contains(QStringLiteral("property:DESCRIPTION"))) << "It has a column already";
                  for (const char* key : {"description", "property:VENDOR", "property:COATING"}) {
                      ASSERT_TRUE(rows.contains(QString::fromLatin1(key))) << key;
                      rows[QString::fromLatin1(key)]->setCheckState(Qt::Checked);
                  }
                  EXPECT_EQ(rows[QStringLiteral("property:COATING")]->text(), QStringLiteral("Property: Coating"));
                  Accept(panel);
              });
    for (const char* text : {"VENDOR", "Acme", "COATING", "Zinc", "Rail"}) {
        EXPECT_TRUE(Shows(text)) << text;
    }
}

TEST_F(DrawingStylesOnSheetTest, TheSizesOfThePartAreListed) {
    AddTopView();
    Click(QStringLiteral("versionsTableButton"));
    EXPECT_TRUE(TheSheet().tables.empty());
    EXPECT_NE(Error().find("only one size"), std::string::npos) << Error();
    ASSERT_TRUE(session.SetGlobalParameter("Length", "20").ok);
    spark3d::document::ConfigurationTable table;
    table.parameters = {"Length"};
    table.rows = {{"Short", {{"Length", "20"}}, {}}, {"Long", {{"Length", "45"}}, {}}};
    table.active = "Short";
    ASSERT_TRUE(session.SetConfigurations(table).ok);
    workspace.RefreshFromDocument();
    Click(QStringLiteral("versionsTableButton"));
    ASSERT_EQ(TheSheet().tables.size(), 1U) << Error();
    EXPECT_TRUE(Shows("SIZE") && Shows("Length") && Shows("Long") && Shows("45"));
}

TEST_F(DrawingStylesOnSheetTest, ASymbolIsMadeFromTheSheetAndPlaced) {
    const int top = AddTopView();
    ClickAndAccept(QStringLiteral("ownSymbolButton"));
    EXPECT_NE(Error().find("nothing drawn"), std::string::npos) << Error();

    Click(QStringLiteral("sheetRectangleButton"));
    ClickAt({30, 30});
    ClickAt({60, 45});
    Canvas().SetTool(DrawingCanvas::Tool::Select);
    Write({33, 35}, QStringLiteral("<GATE>"));
    ClickAndAccept(QStringLiteral("ownSymbolButton"));
    ASSERT_EQ(Canvas().CurrentTool(), DrawingCanvas::Tool::SymbolFrame) << Error();
    ClickAt({25, 25});
    WithPanel([&]() { ClickAt({70, 55}); QApplication::processEvents(); },
              [&](QDialog& panel) {
                  Name(panel, QStringLiteral("Gate"));
                  Accept(panel);
              });
    ASSERT_EQ(Canvas().CurrentTool(), DrawingCanvas::Tool::OwnSymbol) << Error();

    // Beside every edge it stands for itself.
    WithPanel([&]() { ClickAt({40, 80}); QApplication::processEvents(); },
              [&](QDialog& panel) {
                  auto* value = panel.findChild<QLineEdit*>(QStringLiteral("value_GATE"));
                  ASSERT_NE(value, nullptr);
                  value->setText(QStringLiteral("G7"));
                  Accept(panel, {{"scale", 2.0}});
              });
    ASSERT_EQ(TheSheet().symbols.size(), 1U) << Error();
    EXPECT_FALSE(std::get<OwnSign>(TheSheet().symbols[0].sign).hasLeader);
    EXPECT_TRUE(Shows("G7"));
    EXPECT_DOUBLE_EQ(LabelOf(TheSheet().symbols[0].id).height, 7.0);

    // An edge first, and it has an arrow. The panel offers the symbol now.
    ClickAndAccept(QStringLiteral("ownSymbolButton"), {{"symbol", 0}});
    ClickAt(At(top, 25, 0));
    WithPanel([&]() { ClickAt(At(top, 30, -40)); QApplication::processEvents(); }, [&](QDialog& panel) { Accept(panel); });
    ASSERT_EQ(TheSheet().symbols.size(), 2U) << Error();
    EXPECT_TRUE(std::get<OwnSign>(TheSheet().symbols[1].sign).hasLeader);
    const auto& area = Canvas().Graphics().areas;
    EXPECT_TRUE(std::any_of(area.begin(), area.end(), [&](const auto& each) { return each.owner == TheSheet().symbols[1].id; }));

    // It can only go when no sheet needs it.
    ClickAndAccept(QStringLiteral("ownSymbolButton"), {{"symbol", 0}, {"remove", 1}});
    EXPECT_NE(refusal.find("still on a sheet"), std::string::npos) << refusal;
}

} // namespace
