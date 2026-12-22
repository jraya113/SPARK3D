#include "desktop_test_fixture.hpp"
#include "sketch_model_fixture.hpp"

#include <QListWidget>
#include <QTableWidget>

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
        auto* size = panel.findChild<QComboBox*>("size");
        EXPECT_EQ(size->currentText(), "SHS 40x40x3");
        family->setCurrentIndex(0);
        EXPECT_EQ(size->currentText(), "IPE 80");
        EXPECT_TRUE(panel.findChild<QLabel*>("facts")->text().contains("7.64"))
            << panel.findChild<QLabel*>("facts")->text().toStdString();
        Accept(panel, {{"align", 7}});
    });
    ExpectAdded(FeatureType::Frame, 2);
    EXPECT_EQ(Bodies(), 4U);
    EXPECT_NE(Row(session.ListBodies()[1].id + " (IPE 80)"), nullptr);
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
