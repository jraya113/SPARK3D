#include "desktop_test_fixture.hpp"
#include "drawing_canvas.hpp"
#include "formula_reader.hpp"

#include "spark3d/document/length_unit.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QAction>
#include <QRadioButton>
#include <QSettings>
#include <QTabWidget>

using spark3d::document::LengthUnit;

namespace {

class DesktopUnitsTest : public DesktopWorkspaceTest {
protected:
    ~DesktopUnitsTest() override { QSettings(QSettings::IniFormat, QSettings::UserScope, "SPARK3D", "Desktop").remove("newDocumentsInInches"); }

    void UseInches() { ClickAndAccept(QStringLiteral("unitsButton"), {{"unit", 1}}); }

    /// Types a text into a number field, as with the keyboard.
    static void Type(QDialog& dialog, const char* field, const QString& text) {
        auto* box = dialog.findChild<QDoubleSpinBox*>(QLatin1String(field));
        ASSERT_NE(box, nullptr) << field;
        box->setFocus();
        box->selectAll();
        QTest::keyClicks(box, text);
        box->interpretText();
    }
};

} // namespace

TEST_F(DesktopUnitsTest, TheUnitIsChosenAndUndone) {
    auto* shown = workspace.findChild<QToolButton*>(QStringLiteral("unitStatus"));
    EXPECT_EQ(shown->text(), "mm | deg");
    UseInches();
    EXPECT_EQ(workspace.Unit(), LengthUnit::Inch) << status;
    EXPECT_EQ(shown->text(), "in | deg");
    EXPECT_TRUE(workspace.IsModified());
    Run("edit.undo");
    EXPECT_EQ(shown->text(), "mm | deg");
    EXPECT_FALSE(workspace.IsModified());
}

TEST_F(DesktopUnitsTest, PanelsShowAndTakeInches) {
    const auto body = AddBox(25.4, 50.8, 12.7);
    UseInches();
    Select(Face(body, up));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        auto* diameter = panel.findChild<QDoubleSpinBox*>(QStringLiteral("diameter"));
        Type(panel, "diameter", "1/4");
        EXPECT_NEAR(diameter->value(), 6.35, 1e-9);
        EXPECT_TRUE(diameter->text().endsWith("in")) << diameter->text().toStdString();
        EXPECT_TRUE(diameter->text().startsWith("0.25")) << diameter->text().toStdString();
        Type(panel, "diameter", "5 mm");
        EXPECT_NEAR(diameter->value(), 5.0, 1e-9);
        EXPECT_EQ(diameter->text(), QStringLiteral("0.1969 in"));
        Accept(panel, {{"extent", 1}});
    });
    EXPECT_NEAR(Volume(body), 25.4 * 50.8 * 12.7 - kPi * 2.5 * 2.5 * 12.7, 1e-3) << Error();
}

TEST_F(DesktopUnitsTest, FormulasInInchesUseTheParametersInMillimeters) {
    const auto body = AddBox(25.4, 50.8, 12.7);
    ASSERT_TRUE(session.SetGlobalParameter("width", "8").ok);
    UseInches();
    Select(Face(body, up));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        auto* diameter = panel.findChild<QDoubleSpinBox*>(QStringLiteral("diameter"));
        Type(panel, "diameter", "width / 2");
        EXPECT_NEAR(diameter->value(), 4.0, 1e-9);
        Type(panel, "diameter", "width + 1/8 in");
        EXPECT_NEAR(diameter->value(), 11.175, 1e-9);
        Accept(panel, {{"extent", 1}});
    });
    ASSERT_TRUE(session.SetGlobalParameter("width", "2").ok);
    EXPECT_NEAR(Volume(body), 25.4 * 50.8 * 12.7 - kPi * 0.25 * 5.175 * 5.175 * 12.7, 1e-3) << Error();
}

TEST_F(DesktopUnitsTest, AFormulaIsShownInTheUnitOfTheDocument) {
    const auto body = AddBox(25.4, 50.8, 12.7);
    ASSERT_TRUE(session.SetGlobalParameter("width", "4").ok);
    Select(Face(body, up));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        Type(panel, "diameter", "width + 2.54");
        Accept(panel, {{"extent", 1}});
    });
    const double before = Volume(body);
    UseInches();
    const auto open = [&](const std::function<void(QDialog&, QDoubleSpinBox&)>& act) {
        const auto feature = session.ListFeatures().back();
        bool sawPanel = false;
        QTimer::singleShot(0, [&]() {
            auto* panel = OpenDialog();
            ASSERT_NE(panel, nullptr);
            sawPanel = true;
            act(*panel, *panel->findChild<QDoubleSpinBox*>(QStringLiteral("diameter")));
            Accept(*panel);
        });
        emit workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"))->itemDoubleClicked(Row(feature.name.empty() ? feature.id : feature.name), 0);
        QApplication::processEvents();
        EXPECT_TRUE(sawPanel) << status;
    };
    for (int i = 0; i < 2; ++i) {
        open([](QDialog&, QDoubleSpinBox& diameter) {
            EXPECT_EQ(diameter.text(), QStringLiteral("width + 0.1 in = 0.2575 in"));
            diameter.setFocus();
            diameter.interpretText();
        });
        EXPECT_NEAR(Volume(body), before, 1e-6) << "opening the panel changes nothing";
    }
    open([](QDialog& panel, QDoubleSpinBox& diameter) {
        Type(panel, "diameter", "width + 0.2");
        EXPECT_NEAR(diameter.value(), 9.08, 1e-9) << "the number is a length, so it is in inches";
    });
    Run("edit.undo");
    ClickAndAccept(QStringLiteral("unitsButton"), {{"unit", 0}});
    open([](QDialog&, QDoubleSpinBox& diameter) { EXPECT_NEAR(diameter.value(), 6.54, 1e-9) << diameter.text().toStdString(); });
}

TEST(FormulaReaderTest, AFormulaIsNeverShownAsAnotherSize) {
    spark3d::document::DocumentSession session;
    ASSERT_TRUE(session.SetGlobalParameters({{"width", "40"}, {"height", "30"}}).ok);
    const spark3d::ui::desktop::FormulaReader reader([&](const QString& formula) {
        const auto value = session.EvaluateFormula(formula.toStdString());
        return value ? std::optional(value.value) : std::nullopt;
    });
    for (const char* formula : {"sqrt(height * 2 / max(100, width))", "width + 5", "if(width > 2, 3, 4)", "width * height", "width * height + 5", "width / (height + 5) + 1"}) {
        const auto shown = reader.Shown(QString::fromLatin1(formula), LengthUnit::Inch);
        ASSERT_TRUE(shown) << formula;
        const auto typed = spark3d::document::ParseLength(shown->toStdString(), LengthUnit::Inch, reader.KindOf());
        ASSERT_TRUE(typed) << formula;
        EXPECT_NEAR(*reader(QString::fromStdString(typed->formula)), *reader(QString::fromLatin1(formula)), 1e-9) << formula << " shown as " << shown->toStdString();
    }
}

TEST_F(DesktopUnitsTest, MillimeterPanelsTakeInches) {
    Select(Face(AddBox(100, 100, 10), up));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        Type(panel, "diameter", "1 1/2 in");
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("diameter"))->value(), 38.1, 1e-9);
        panel.reject();
    });
}

TEST_F(DesktopUnitsTest, OpeningAPanelInInchesChangesNothing) {
    const auto body = AddBox(10.0, 33.3333, 7.0);
    UseInches();
    const double before = Volume(body);
    const auto feature = session.ListFeatures().front();
    bool sawPanel = false;
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        sawPanel = true;
        for (auto* box : panel->findChildren<QDoubleSpinBox*>()) {
            box->setFocus();
            box->interpretText();
        }
        Accept(*panel);
    });
    auto* row = Row(feature.name.empty() ? feature.id : feature.name);
    ASSERT_NE(row, nullptr);
    emit workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"))->itemDoubleClicked(row, 0);
    QApplication::processEvents();
    EXPECT_TRUE(sawPanel) << status;
    EXPECT_DOUBLE_EQ(Volume(body), before);
}

TEST_F(DesktopUnitsTest, NewDocumentsCanStartInInches) {
    ClickAndAccept(QStringLiteral("unitsButton"), {{"unit", 1}, {"newDocuments", 1}});
    Run("file.new");
    EXPECT_EQ(workspace.Unit(), LengthUnit::Inch) << status;
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_FALSE(session.CanUndo());
}

TEST_F(DesktopUnitsTest, ANewPartAssemblyOrDrawingAsksForTheUnit) {
    const auto choose = [this](const char* menu, const char* unit) {
        bool asked = false;
        QTimer::singleShot(0, &workspace, [&]() {
            if (auto* ask = workspace.findChild<QDialog*>(QStringLiteral("newDocumentDialog"))) {
                asked = true;
                if (unit) {
                    ask->findChild<QRadioButton*>(QLatin1String(unit))->setChecked(true);
                    ask->accept();
                } else {
                    ask->reject();
                }
            }
        });
        workspace.findChild<QAction*>(QLatin1String(menu))->trigger();
        QApplication::processEvents(); // The timer must not outlive this call when nothing was asked.
        return asked;
    };
    const auto width = [this]() {
        auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        for (int i = 0; i < ribbon->count(); ++i) {
            if (ribbon->tabText(i) == QStringLiteral("Drawing") || ribbon->tabText(i) == QStringLiteral("Place Views")) {
                ribbon->setCurrentIndex(i);
            }
        }
        return workspace.findChild<spark3d::ui::desktop::DrawingCanvas*>()->CurrentSheet().width;
    };

    EXPECT_TRUE(choose("menu.newPart", "inch"));
    EXPECT_EQ(workspace.Unit(), LengthUnit::Inch);
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_DOUBLE_EQ(width(), 431.8); // An inch document starts with an ANSI sheet.

    EXPECT_TRUE(choose("menu.newAssembly", "metric"));
    EXPECT_EQ(workspace.Unit(), LengthUnit::Millimeter);
    EXPECT_DOUBLE_EQ(width(), 420.0);
    EXPECT_TRUE(choose("menu.newDrawing", nullptr));
    EXPECT_EQ(workspace.Unit(), LengthUnit::Millimeter);
    EXPECT_TRUE(choose("menu.newDrawing", "inch"));
    EXPECT_EQ(workspace.Unit(), LengthUnit::Inch);
    EXPECT_DOUBLE_EQ(width(), 431.8);
}

TEST_F(DesktopUnitsTest, MeasuringFollowsTheUnit) {
    const auto body = AddBox(25.4, 50.8, 12.7);
    UseInches();
    SelectionInfo item;
    item.kind = SelectionKind::Body;
    item.bodyId = body;
    const auto measured = spark3d::viewport::Measure(session, {item});
    QStringList all;
    for (const auto& row : measured.rows) {
        all << row.value;
    }
    EXPECT_TRUE(all.contains(QStringLiteral("1 × 2 × 0.5 in"))) << all.join("; ").toStdString();
    EXPECT_TRUE(all.contains(QStringLiteral("1 in³"))) << all.join("; ").toStdString();
}

TEST(DrawingUnitsTest, DimensionsAreWrittenInInches) {
    spark3d::drawing::Dimension dimension;
    dimension.unit = 25.4;
    EXPECT_EQ(spark3d::drawing::DimensionText(dimension, 38.1), "1.500");
}
