#include "desktop_test_fixture.hpp"
#include "sketch_model_fixture.hpp"

#include "drawing_canvas.hpp"
#include "spark3d/generators/harness_plan.hpp"

#include <QDialogButtonBox>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>

#include <algorithm>

namespace {

using spark3d::tests::Drawing;

class DesktopFrameTest : public DesktopWorkspaceTest {
protected:
    void AddSketch(const Drawing& drawing) {
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.name = "Lines";
        f.sketch = std::make_shared<const spark3d::document::SketchData>(drawing.Data());
        const auto result = session.AddFeature(f);
        ASSERT_TRUE(result.ok) << result.error;
        workspace.RefreshFromDocument();
    }
    std::size_t Bodies() const { return session.ListBodies().size(); }
};

TEST_F(DesktopFrameTest, FrameNeedsLines) {
    Click("frameButton");
    EXPECT_EQ(Bodies(), 0U);
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(DesktopFrameTest, FrameAlongASketchGetsACutList) {
    AddSketch(Drawing().Rect({0, 0}, {600, 400}));
    ClickAndUse("frameButton", [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QListWidget*>("sketches")->count(), 1);
        auto* family = panel.findChild<QComboBox*>("family");
        auto* size = panel.findChild<QComboBox*>("memberSize");
        EXPECT_EQ(size->currentText(), "SHS 40x40x3");
        EXPECT_EQ(size->itemText(0), "SHS 15x15x1.5") << "The list goes from small to large";
        family->setCurrentIndex(0);
        EXPECT_EQ(size->currentText(), "IPE 80");
        EXPECT_TRUE(panel.findChild<QLabel*>("facts")->text().contains("7.64"))
            << panel.findChild<QLabel*>("facts")->text().toStdString();
        Accept(panel, {{"align", 7}});
    });
    ExpectAdded(FeatureType::Frame, 2);
    EXPECT_EQ(Bodies(), 4U);
    EXPECT_NE(Row(NameOf(session.ListBodies()[1].id) + " (IPE 80)"), nullptr);
    EXPECT_DOUBLE_EQ(session.ListFeatures().back().parameters.at("alignV"), -1.0);
    EXPECT_DOUBLE_EQ(session.ListFeatures().back().parameters.at("alignU"), 0.0);

    ClickAndUse("cutListButton", [&](QDialog& dialog) {
        auto* table = dialog.findChild<QTableWidget*>("cutListTable");
        ASSERT_NE(table, nullptr);
        EXPECT_EQ(table->rowCount(), 2);
        EXPECT_EQ(table->item(0, 1)->text(), "2");
        EXPECT_EQ(table->item(0, 2)->text(), "IPE 80");
        dialog.reject();
    });
}

TEST_F(DesktopFrameTest, CutListPlansTheStockBars) {
    AddSketch(Drawing().Rect({0, 0}, {600, 400}));
    ClickAndUse("frameButton", [&](QDialog& panel) { Accept(panel, {}); });
    ASSERT_EQ(Bodies(), 4U);
    const QString csv = folder.filePath("bars.csv");
    ClickAndUse("cutListButton", [&](QDialog& list) {
        QTimer::singleShot(0, [&]() {
            auto* plan = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(plan, nullptr);
            ASSERT_EQ(plan->objectName(), "stockBarsDialog");
            const auto* buy = plan->findChild<QTableWidget*>("barsToBuy");
            const auto* cuts = plan->findChild<QTableWidget*>("barCuts");
            ASSERT_EQ(buy->rowCount(), 1);
            plan->findChild<QDoubleSpinBox*>("barLength")->setValue(6000);
            EXPECT_EQ(buy->item(0, 2)->text(), "1") << "Two meters fit on one bar";
            EXPECT_EQ(cuts->rowCount(), 1);
            plan->findChild<QDoubleSpinBox*>("barLength")->setValue(1300);
            EXPECT_EQ(plan->findChild<QDoubleSpinBox*>("barLength1")->value(), 1300) << "The section has no length of its own";
            EXPECT_EQ(buy->item(0, 2)->text(), "2");
            plan->findChild<QDoubleSpinBox*>("barLength1")->setValue(500);
            EXPECT_TRUE(plan->findChild<QLabel*>("barNote")->text().contains("Longer than a bar"));
            plan->findChild<QDoubleSpinBox*>("barLength1")->setValue(1300);
            PickFile(csv);
            plan->findChild<QPushButton*>("saveBarCuts")->click();
            plan->findChild<QDoubleSpinBox*>("barLength")->setValue(6000);
            plan->reject();
        });
        list.findChild<QPushButton*>("stockBars")->click();
        list.reject();
    });
    QFile file(csv);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << status;
    EXPECT_TRUE(file.readAll().contains("SHS 40x40x3"));
}

TEST_F(DesktopFrameTest, A3DSketchAloneIsEnough) {
    using namespace spark3d::document;
    SpaceSketch post;
    post.points.push_back({post.nextId++, {0, 0, 0}});
    post.points.push_back({post.nextId++, {0, 0, 800}});
    post.curves.push_back({post.nextId++, SpaceCurveKind::Line, {1, 2}});
    FeatureNode drawn;
    drawn.type = FeatureType::Sketch3D;
    drawn.name = "Post";
    drawn.space = std::make_shared<const SpaceSketch>(post);
    for (const auto& [button, type] : {std::pair{"frameButton", FeatureType::Frame}, std::pair{"pipeButton", FeatureType::Pipe}}) {
        const auto result = session.AddFeature(drawn);
        ASSERT_TRUE(result.ok) << result.error;
        workspace.RefreshFromDocument();
        ClickAndAccept(button);
        ExpectAdded(type, 2);
        ASSERT_EQ(Bodies(), 1U) << button << ": " << Error();
        EXPECT_NEAR(session.ListBodies().front().bounds.max.z, 800.0, 1.0e-3) << button;
        ASSERT_TRUE(session.Undo().ok);
        ASSERT_TRUE(session.Undo().ok);
        workspace.RefreshFromDocument();
        ASSERT_TRUE(session.ListFeatures().empty());
    }
}
TEST_F(DesktopFrameTest, ADrawingListsWhatToCut) {
    AddBox(10, 10, 10);
    Click("cutTableButton");
    EXPECT_NE(Error().find("frames, pipes and cables"), std::string::npos) << Error();
    AddSketch(Drawing().Rect({0, 0}, {600, 400}));
    ClickAndAccept("frameButton");
    Click("cutTableButton");
    const auto& canvas = *workspace.findChild<spark3d::ui::desktop::DrawingCanvas*>("drawingCanvas");
    ASSERT_EQ(canvas.CurrentSheet().tables.size(), 1U) << Error();
    EXPECT_EQ(canvas.CurrentSheet().tables[0].kind, spark3d::drawing::TableKind::Cuts);
    const auto& labels = canvas.Graphics().labels;
    EXPECT_TRUE(std::any_of(labels.begin(), labels.end(), [](const auto& label) { return label.text == "640"; })) << "The long members with their miters";
}

TEST_F(DesktopFrameTest, CapsAndGussetsUseTheSelectedFaces) {
    const auto floor = AddBox(200, 100, 10);
    const auto wall = AddBox(10, 100, 200, {0, 0, 10});
    Select(Face(floor, {0, 0, 1}));
    ClickAndUse("gussetButton", [&](QDialog& panel) {
        Select(Face(wall, {1, 0, 0}));
        Accept(panel, {{"count", 2}, {"leg", 60}});
    });
    ExpectAdded(FeatureType::Gusset, 3);
    EXPECT_EQ(Bodies(), 4U);

    Select(Face(wall, {0, 0, 1}));
    ClickAndAccept("endCapButton", {{"kind", 1}, {"width", 120}, {"height", 40}});
    ExpectAdded(FeatureType::EndCap, 4);
    EXPECT_EQ(Bodies(), 5U);
}

TEST_F(DesktopFrameTest, MemberIsTrimmedToAFace) {
    AddSketch(Drawing().Chain({{0, 0}, {300, 0}}, false));
    ClickAndAccept("frameButton");
    ExpectAdded(FeatureType::Frame, 2);
    const auto member = session.ListBodies().front().id;
    const auto wall = AddBox(20, 200, 200, {350, -100, -100});
    Select(Face(member, {1, 0, 0}));
    ClickAndUse("trimMemberButton", [&](QDialog& panel) {
        Select(Face(wall, {-1, 0, 0}));
        Accept(panel);
    });
    ExpectAdded(FeatureType::TrimMember, 4);
    EXPECT_NEAR(session.ListBodies().front().bounds.max.x, 350.0, 1.0e-3);
}

TEST_F(DesktopFrameTest, PipePanelOffersTubesAndStandardSizes) {
    AddSketch(Drawing().Chain({{0, 0}, {400, 0}, {400, 300}}, false));
    ClickAndUse("pipeButton", [&](QDialog& panel) {
        auto* facts = panel.findChild<QLabel*>("facts");
        EXPECT_TRUE(facts->text().contains("682.8")) << facts->text().toStdString();
        panel.findChild<QComboBox*>("kind")->setCurrentIndex(1);
        EXPECT_GT(panel.findChild<QComboBox*>("size")->count(), 5);
        EXPECT_TRUE(facts->text().contains("Elbows: 1")) << facts->text().toStdString();
        Accept(panel, {{"flanges", 1}});
    });
    ExpectAdded(FeatureType::Pipe, 2);
    EXPECT_EQ(Bodies(), 5U);
}

TEST_F(DesktopFrameTest, PipePanelAddsFittingsAndASlope) {
    AddSketch(Drawing().Chain({{0, 0}, {900, 0}}, false).Chain({{400, 0}, {400, 300}}, false));
    ClickAndUse("pipeButton", [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QComboBox*>("branchSize")->isHidden());
        panel.findChild<QComboBox*>("kind")->setCurrentIndex(1);
        EXPECT_FALSE(panel.findChild<QComboBox*>("branchSize")->isHidden());
        EXPECT_TRUE(panel.findChild<QCheckBox*>("tees")->isChecked());
        EXPECT_TRUE(panel.findChild<QComboBox*>("endSize")->isHidden());
        EXPECT_TRUE(panel.findChild<QComboBox*>("up")->isHidden());
        Accept(panel, {{"size", 5}, {"branchSize", 5}, {"flanges", 3}, {"endSize", 3}, {"slope", 1.5}});
    });
    ExpectAdded(FeatureType::Pipe, 2);
    EXPECT_EQ(Bodies(), 7U) << "three pipes, a tee and three reducers";
    const auto pipe = session.ListFeatures().back();
    EXPECT_DOUBLE_EQ(pipe.parameters.at("pipeEnd"), 2.0);
    EXPECT_DOUBLE_EQ(pipe.parameters.at("flanges"), 0.0);
    // The pipe rises 1.5 % up to where the 76 mm reducer starts.
    EXPECT_NEAR(session.ListBodies().front().bounds.max.z, 0.5 * 60.3 + 0.015 * (900.0 - 76.0), 0.05);
}

TEST_F(DesktopFrameTest, HoseConnectsTwoBodies) {
    const auto first = AddBox(50, 50, 50);
    const auto second = AddBox(50, 50, 50, {400, 200, 0});
    Select(Face(first, {1, 0, 0}));
    ClickAndUse("pipeButton", [&](QDialog& panel) {
        Select(Face(second, {-1, 0, 0}), true);
        panel.findChild<QComboBox*>("kind")->setCurrentIndex(3);
        EXPECT_TRUE(panel.findChild<QComboBox*>("size")->isHidden());
        EXPECT_TRUE(panel.findChild<QComboBox*>("routeStyle")->isHidden());
        EXPECT_FALSE(panel.findChild<QDoubleSpinBox*>("length")->isHidden());
        EXPECT_TRUE(panel.findChild<QLabel*>("facts")->text().contains("Hose to cut")) << panel.findChild<QLabel*>("facts")->text().toStdString();
        panel.findChild<QCheckBox*>("sleeves")->setChecked(true);
        Accept(panel, {{"radius", 60}});
    });
    ExpectAdded(FeatureType::Pipe, 3);
    EXPECT_EQ(Bodies(), 5U);
}

TEST_F(DesktopFrameTest, PipeConnectsTheSelectedFacesOfTwoBodies) {
    const auto first = AddBox(50, 50, 50);
    const auto second = AddBox(50, 50, 50, {300, 200, 0});
    Select(Face(first, {1, 0, 0}));
    ClickAndUse("pipeButton", [&](QDialog& panel) {
        auto* source = panel.findChild<QComboBox*>("source");
        EXPECT_EQ(source->currentIndex(), 2);
        EXPECT_FALSE(panel.findChild<QComboBox*>("routeStyle")->isHidden());
        Select(Face(second, {-1, 0, 0}), true);
        Accept(panel);
    });
    ExpectAdded(FeatureType::Pipe, 3);
    EXPECT_EQ(Bodies(), 3U);
    const auto pipe = session.ListFeatures().back();
    EXPECT_EQ(pipe.targetFaceIds.size(), 2U);
    EXPECT_TRUE(pipe.targetEdgeIds.empty());
    EXPECT_NEAR(session.ListBodies()[2].bounds.min.x, 50.0, 1.0e-3);
    EXPECT_NEAR(session.ListBodies()[2].bounds.max.x, 300.0, 1.0e-3);
}

/// Runs `use` with the next dialog above the open panel.
void InTheDialogAbove(QWidget* panel, const std::function<void(QDialog&)>& use) {
    QTimer::singleShot(0, [panel, use]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        ASSERT_NE(dialog, panel);
        use(*dialog);
    });
}

TEST_F(DesktopFrameTest, WiresGetPinsFromAWireList) {
    AddSketch(Drawing().Chain({{0, 0}, {400, 0}, {400, 300}}, false));
    QFile list(folder.filePath("list.csv"));
    ASSERT_TRUE(list.open(QIODevice::WriteOnly));
    list.write("Wire,From,From pin,To,To pin,AWG,Color,Signal\nA1,J1,1,X5,3,18,red,+12V\nA2,J1,2,X5,1,18,black,GND\n");
    list.close();
    ClickAndUse("harnessButton", [&](QDialog& panel) {
        InTheDialogAbove(&panel, [&](QDialog& dialog) {
            auto* connectors = dialog.findChild<QTableWidget*>("harnessConnectors");
            auto* wires = dialog.findChild<QTableWidget*>("harnessWires");
            auto* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            ASSERT_EQ(connectors->rowCount(), 2);
            EXPECT_EQ(wires->rowCount(), 1) << "that of the panel";
            EXPECT_TRUE(wires->item(0, 8)->text().contains("mm"));
            bool ok1 = false;
            ASSERT_TRUE(QMetaObject::invokeMethod(&dialog, "LoadList", Q_RETURN_ARG(bool, ok1), Q_ARG(QString, list.fileName())));
            EXPECT_TRUE(ok1);
            ASSERT_EQ(wires->rowCount(), 2);
            EXPECT_EQ(connectors->item(1, 0)->text(), "X5");
            EXPECT_EQ(connectors->item(1, 3)->text(), "1-3");
            EXPECT_TRUE(dialog.findChild<QLabel*>("harnessMessage")->text().contains("X5"));
            // A new name of a pin goes along to its wire.
            connectors->item(1, 3)->setText("1, 2, OUT");
            EXPECT_EQ(qobject_cast<QComboBox*>(wires->cellWidget(0, 4))->currentText(), "OUT");
            connectors->item(1, 3)->setText("1");
            EXPECT_FALSE(ok->isEnabled()) << "the pin of a wire is gone";
            connectors->item(1, 3)->setText("1, OUT");
            qobject_cast<QComboBox*>(wires->cellWidget(0, 4))->setCurrentIndex(1);
            EXPECT_TRUE(ok->isEnabled()) << dialog.findChild<QLabel*>("harnessMessage")->text().toStdString();
            dialog.findChild<QPushButton*>("addHarnessWire")->click();
            EXPECT_EQ(wires->rowCount(), 3);
            EXPECT_TRUE(ok->isEnabled());
            const QString saved = folder.filePath("saved.csv");
            ASSERT_TRUE(QMetaObject::invokeMethod(&dialog, "SaveList", Q_RETURN_ARG(bool, ok1), Q_ARG(QString, saved)));
            EXPECT_TRUE(ok1 && QFile::exists(saved));
            dialog.accept();
        });
        panel.findChild<QPushButton*>("wiresAndPins")->click();
        EXPECT_TRUE(panel.findChild<QComboBox*>("wireFrom1")->isHidden());
        EXPECT_TRUE(panel.findChild<QLabel*>("facts")->text().startsWith("3 wires and 2 connectors"));
        Accept(panel);
    });
    ExpectAdded(FeatureType::Harness, 2);
    const auto f = session.ListFeatures().back();
    ASSERT_TRUE(f.harness);
    ASSERT_EQ(f.harness->wires.size(), 3U);
    EXPECT_EQ(f.harness->wires[0].toPin, "OUT");
    EXPECT_FALSE(f.parameters.contains("count"));
    EXPECT_EQ(Bodies(), 3U) << "the cable and two connectors";
}

TEST_F(DesktopFrameTest, AHarnessIsDrawnFlat) {
    Click("harnessSheetButton");
    EXPECT_TRUE(session.ListFeatures().empty()) << "without a cable it only says so";
    AddSketch(Drawing().Chain({{0, 0}, {400, 0}, {400, 300}}, false));
    ClickAndUse("harnessButton", [&](QDialog& panel) { Accept(panel); });
    ClickAndUse("harnessSheetButton", [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QComboBox*>("harness")->isHidden()) << "there is one only";
        Accept(panel);
    });
    auto& canvas = *workspace.findChild<spark3d::ui::desktop::DrawingCanvas*>("drawingCanvas");
    ASSERT_EQ(canvas.CurrentSheet().tables.size(), 3U);
    const auto shows = [&](const std::string& text) {
        const auto& labels = canvas.Graphics().labels;
        return std::any_of(labels.begin(), labels.end(), [&](const auto& label) { return label.text == text; });
    };
    EXPECT_TRUE(shows("J2"));
    EXPECT_TRUE(shows("J1.1"));
    EXPECT_TRUE(shows("1:2") || shows("1:5")) << "the scale in the title block";
    EXPECT_TRUE(canvas.Graphics().lost.empty());
}

TEST_F(DesktopFrameTest, HarnessPanelNamesTheEndsOfTheRoute) {
    AddSketch(Drawing().Chain({{0, 0}, {400, 0}, {400, 300}}, false));
    ClickAndUse("harnessButton", [&](QDialog& panel) {
        auto* from = panel.findChild<QComboBox*>("wireFrom1");
        auto* to = panel.findChild<QComboBox*>("wireTo1");
        ASSERT_EQ(from->count(), 2);
        EXPECT_EQ(from->currentText(), "End 1 (0.0, 0.0, 0.0)");
        EXPECT_EQ(to->currentIndex(), 1);
        EXPECT_TRUE(panel.findChild<QLabel*>("facts")->text().startsWith("Wire 1 is 6"));
        Accept(panel, {{"count", 2}});
    });
    ExpectAdded(FeatureType::Harness, 2);
    const auto values = session.ListFeatures().back().parameters;
    EXPECT_DOUBLE_EQ(values.at("wireTo2"), 1.0);
    EXPECT_FALSE(values.contains("wireTo3"));
    ClickAndUse("cutListButton", [&](QDialog& dialog) {
        EXPECT_EQ(dialog.findChild<QTableWidget*>("cutListTable")->item(0, 1)->text(), "2");
        dialog.reject();
    });
}

TEST_F(DesktopFrameTest, HarnessPanelAddsAConnectorToTheShownEnd) {
    AddSketch(Drawing().Chain({{0, 0}, {400, 0}, {400, 300}}, false));
    ClickAndUse("harnessButton", [&](QDialog& panel) {
        auto* end = panel.findChild<QComboBox*>("end");
        ASSERT_EQ(end->count(), 2);
        end->setCurrentIndex(1);
        EXPECT_TRUE(panel.findChild<QComboBox*>("connector1")->isHidden());
        EXPECT_FALSE(panel.findChild<QComboBox*>("connector2")->isHidden());
        panel.findChild<QComboBox*>("connector2")->setCurrentIndex(2);
        Accept(panel);
    });
    ExpectAdded(FeatureType::Harness, 2);
    EXPECT_EQ(Bodies(), 2U);
    const auto values = session.ListFeatures().back().parameters;
    EXPECT_FALSE(values.contains("connector1"));
    EXPECT_DOUBLE_EQ(values.at("connector2"), 2.0);
}

} // namespace
