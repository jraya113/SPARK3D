#include "desktop_test_fixture.hpp"
#include "sketch_model_fixture.hpp"

#include <QCheckBox>
#include <QToolButton>

namespace {

class DesktopMoldTest : public DesktopWorkspaceTest {
protected:
    static QString Facts(const QDialog& panel) {
        return panel.findChild<QLabel*>("facts")->text();
    }
};

TEST_F(DesktopMoldTest, DraftAnalysisColorsTheOnlyBody) {
    AddBox(40, 30, 20);
    ClickAndUse("draftAnalysisButton", [&](QDialog& panel) {
        // The top and the bottom are 1200 of 5200 mm^2 each.
        EXPECT_TRUE(Facts(panel).contains("Cavity side: 23.1 %")) << Facts(panel).toStdString();
        EXPECT_TRUE(Facts(panel).contains("wanted draft: 53.8 %")) << Facts(panel).toStdString();
        panel.findChild<QDoubleSpinBox*>("angle")->setValue(0.0);
        EXPECT_TRUE(Facts(panel).contains("wanted draft: 0.0 %")) << Facts(panel).toStdString();
        panel.findChild<QComboBox*>("axis")->setCurrentIndex(0);
        EXPECT_TRUE(Facts(panel).contains("Core side: 11.5 %")) << Facts(panel).toStdString();
        panel.accept();
    });
    EXPECT_EQ(session.ListFeatures().size(), 1U); // It changes nothing.
}

TEST_F(DesktopMoldTest, WallThicknessFollowsItsLimits) {
    AddBox(40, 30, 3);
    ClickAndUse("wallThicknessButton", [&](QDialog& panel) {
        EXPECT_TRUE(Facts(panel).contains("Thinnest: 3 mm, thickest: 40 mm")) << Facts(panel).toStdString();
        EXPECT_TRUE(Facts(panel).contains("Too thin: 0.0 %")) << Facts(panel).toStdString();
        panel.findChild<QDoubleSpinBox*>("least")->setValue(3.5);
        EXPECT_FALSE(Facts(panel).contains("Too thin: 0.0 %")) << Facts(panel).toStdString();
        panel.reject();
    });
}

TEST_F(DesktopMoldTest, MoldMakesACavityAndACore) {
    AddBox(40, 30, 20);
    ClickAndAccept("moldButton", {{"sideMargin", 10}, {"cavityMargin", 15}, {"coreMargin", 5}});
    ExpectAdded(FeatureType::MoldSplit, 2);
    ASSERT_EQ(session.ListBodies().size(), 3U);
    double tool = 0.0;
    for (const auto& body : session.ListBodies()) {
        tool += body.volume;
    }
    EXPECT_NEAR(tool, 60.0 * 50.0 * 40.0, 1.0); // The block, with the part in it
    EXPECT_EQ(session.ListBodies()[1].name, "Cavity");
    EXPECT_EQ(session.ListBodies()[2].name, "Core");
}

TEST_F(DesktopMoldTest, MoldPanelAddsARunner) {
    const auto box = AddBox(40, 30, 20);
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.sketch = std::make_shared<const spark3d::document::SketchData>(
        spark3d::tests::Drawing().Chain({{60, 15}, {40, 15}}, false).Data());
    ASSERT_TRUE(session.AddFeature(sketch).ok);
    workspace.RefreshFromDocument();
    Select(box);
    ClickAndUse("moldButton", [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>("slideMargin")->isHidden());
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>("nozzle")->isHidden());
        auto* runner = panel.findChild<QComboBox*>("runner");
        ASSERT_EQ(runner->count(), 2);
        runner->setCurrentIndex(1);
        EXPECT_FALSE(panel.findChild<QDoubleSpinBox*>("nozzle")->isHidden());
        Accept(panel, {{"runnerDiameter", 5}});
    });
    ExpectAdded(FeatureType::MoldSplit, 3);
    EXPECT_EQ(session.ListBodies().size(), 3U);
    EXPECT_EQ(session.ListFeatures().back().referenceFeatureIds.size(), 1U);
}

TEST_F(DesktopMoldTest, CurvatureGivesTheSmallestRadii) {
    AddCylinder(); // Radius 18
    ClickAndUse("curvatureButton", [&](QDialog& panel) {
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>("radius")->value(), 18.0, 1.0e-3);
        EXPECT_TRUE(Facts(panel).contains("outwards: 18 mm")) << Facts(panel).toStdString();
        EXPECT_TRUE(Facts(panel).contains("inwards: none")) << Facts(panel).toStdString();
        panel.findChild<QComboBox*>("show")->setCurrentIndex(2);
        EXPECT_TRUE(Facts(panel).contains("Saddle")) << Facts(panel).toStdString();
        panel.accept();
    });
    ClickAndUse("smoothnessButton", [&](QDialog& panel) {
        EXPECT_TRUE(Facts(panel).contains("left out: 2")) << Facts(panel).toStdString();
        panel.findChild<QDoubleSpinBox*>("sharp")->setValue(120.0);
        EXPECT_TRUE(Facts(panel).contains("(G0): 2")) << Facts(panel).toStdString();
        EXPECT_TRUE(Facts(panel).contains("Largest angle: 90")) << Facts(panel).toStdString();
        panel.accept();
    });
    ClickAndAccept("zebraButton", {{"count", 30}, {"direction", 1}});
    EXPECT_EQ(session.ListFeatures().size(), 1U); // They change nothing.
}

TEST_F(DesktopMoldTest, CoolingAndPinsKnowTheirMold) {
    AddBox(40, 30, 20);
    ClickAndUse("moldButton", [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>("columnGap")->isHidden());
        panel.findChild<QCheckBox*>("flipped")->setChecked(true); // The cavity is below the part.
        Accept(panel, {{"columns", 2}});
    });
    ExpectAdded(FeatureType::MoldSplit, 2);
    const auto cavity = session.ListFeatures().back().outputBodyId;
    Select(cavity);
    ClickAndUse("moldCoolingButton", [&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QCheckBox*>("flipped")->isChecked()) << "the part lies above the cavity";
        EXPECT_TRUE(panel.findChild<QComboBox*>("sketch")->isHidden());
        Accept(panel, {{"count", 1}});
    });
    ExpectAdded(FeatureType::MoldCooling, 3);
    Select(cavity + ".core");
    ClickAndUse("ejectorPinsButton", [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QCheckBox*>("flipped")->isChecked());
        panel.findChild<QComboBox*>("size")->setCurrentIndex(2);
        Accept(panel, {{"count", 4}});
    });
    ExpectAdded(FeatureType::EjectorPins, 4);
    EXPECT_EQ(session.ListFeatures().back().toolBodyId, cavity);
    EXPECT_DOUBLE_EQ(session.ListFeatures().back().parameters.at("diameter"), 3.0);
    EXPECT_EQ(session.ListBodies().size(), 7U);
}

TEST_F(DesktopMoldTest, MoldBaseFindsTheCavityAndThePins) {
    AddBox(40, 30, 20);
    ClickAndAccept("moldButton");
    ExpectAdded(FeatureType::MoldSplit, 2);
    const auto cavity = session.ListFeatures().back().outputBodyId;
    Select(cavity + ".core");
    ClickAndUse("ejectorPinsButton", [&](QDialog& panel) { Accept(panel, {{"count", 2}, {"behind", 80}}); });
    ExpectAdded(FeatureType::EjectorPins, 3);
    const auto pins = session.ListFeatures().back().id;
    Select(cavity + ".core");
    ClickAndUse("moldBaseButton", [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>("pins")->currentIndex(), 1);
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>("stroke")->isHidden());
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>("width")->isHidden());
        auto* size = panel.findChild<QComboBox*>("size");
        size->setCurrentIndex(1);
        EXPECT_FALSE(panel.findChild<QDoubleSpinBox*>("width")->isHidden());
        size->setCurrentIndex(size->findText("246 x 296 mm"));
        Accept(panel);
    });
    ExpectAdded(FeatureType::MoldBase, 4);
    const auto base = session.ListFeatures().back();
    EXPECT_EQ(base.toolBodyId, cavity);
    EXPECT_EQ(base.referenceFeatureId, pins);
    EXPECT_DOUBLE_EQ(base.parameters.at("width"), 246.0);
    EXPECT_DOUBLE_EQ(base.parameters.at("length"), 296.0);
    EXPECT_EQ(session.ListBodies().size(), 5U + 34U);
}

} // namespace
