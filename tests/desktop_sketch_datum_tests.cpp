// Project Geometry with the planes, axes and points of the model

#include "desktop_test_fixture.hpp"
#include "sketch_canvas.hpp"

#include <algorithm>
#include <map>
#include <string>

namespace {

using spark3d::sketch::SketchEditor;
using spark3d::ui::desktop::SketchCanvas;
namespace param = spark3d::document::param;

class DesktopSketchDatumTest : public DesktopWorkspaceTest {
protected:
    DesktopSketchDatumTest() {
        workspace.resize(1200, 800);
        workspace.show();
    }

    SketchCanvas* Canvas() { return workspace.findChild<SketchCanvas*>(QStringLiteral("sketchCanvas")); }
    const spark3d::document::SketchData& Drawn() { return Canvas()->Editor().Data(); }

    void ClickRow(const std::string& name) {
        auto* row = Row(name);
        ASSERT_NE(row, nullptr) << name;
        emit row->treeWidget()->itemClicked(row, 0);
        QCoreApplication::processEvents();
    }

    /// A real click of the mouse, which does nothing while the browser is off.
    void ClickInTree(const std::string& name) {
        auto* row = Row(name);
        ASSERT_NE(row, nullptr) << name;
        auto* tree = row->treeWidget();
        for (auto* above = row->parent(); above; above = above->parent()) {
            above->setExpanded(true);
        }
        tree->scrollToItem(row);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(row).center());
        QCoreApplication::processEvents();
    }

    void StartOn(const std::string& plane) {
        Click(QStringLiteral("startSketchButton"));
        ClickRow(plane);
        ASSERT_NE(Canvas(), nullptr) << status;
    }

    void ClickAt(double u, double v) { QTest::mouseClick(Canvas(), Qt::LeftButton, {}, Canvas()->ToScreen({u, v}).toPoint()); }

    void DoubleClickInBrowser(const std::string& text) {
        auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
        const auto items =
            browser->findItems(QString::fromStdString(text), Qt::MatchContains | Qt::MatchRecursive);
        ASSERT_FALSE(items.isEmpty()) << text;
        emit browser->itemDoubleClicked(items.front(), 0);
    }

    std::string AddWork(FeatureType type, const std::string& name, const std::map<std::string, double>& parameters) {
        FeatureNode f;
        f.type = type;
        f.name = name;
        for (const auto& [key, value] : parameters) {
            f.parameters[key] = value;
        }
        EXPECT_TRUE(session.AddFeature(f).ok);
        workspace.RefreshFromDocument();
        return session.ListFeatures().back().id;
    }
};

TEST_F(DesktopSketchDatumTest, TheBrowserGivesPlanesAxesAndTheOrigin) {
    StartOn("XY Plane");
    Click(QStringLiteral("sketch.project"));
    ClickInTree("XZ Plane");
    ASSERT_EQ(Drawn().curves.size(), 1u) << status;
    ClickInTree("Y Axis");
    ASSERT_EQ(Drawn().curves.size(), 2u) << status;
    ClickInTree("Center Point");
    EXPECT_NE(status.find("Center Point"), std::string::npos) << status;
    EXPECT_TRUE(std::any_of(Drawn().points.begin(), Drawn().points.end(), [](const auto& p) { return p.fixed && p.at.u == 0.0 && p.at.v == 0.0; }));
    ClickInTree("XY Plane");
    EXPECT_NE(status.find("parallel"), std::string::npos) << status;
    EXPECT_EQ(Drawn().curves.size(), 2u);
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Project) << "it goes on";
}

TEST_F(DesktopSketchDatumTest, TheBrowserTakesNothingElseWhileItRuns) {
    AddBox(40, 30, 10);
    StartOn("XY Plane");
    auto* tree = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
    EXPECT_FALSE(tree->isEnabled());
    Click(QStringLiteral("sketch.project"));
    EXPECT_TRUE(tree->isEnabled());
    const auto features = session.ListFeatures().size();
    auto* row = Row(session.ListFeatures().front().name);
    ASSERT_NE(row, nullptr);
    const QPoint at = tree->visualItemRect(row).center();
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, at);
    QTest::mouseDClick(tree->viewport(), Qt::LeftButton, {}, at);
    QTest::keyClick(tree, Qt::Key_Delete);
    EXPECT_EQ(OpenDialog(), nullptr);
    EXPECT_EQ(session.ListFeatures().size(), features);
    EXPECT_TRUE(Drawn().curves.empty());
    EXPECT_TRUE(Canvas()->isVisible());

    Canvas()->SetTool(SketchCanvas::Tool::Line);
    EXPECT_FALSE(tree->isEnabled());
    Click(QStringLiteral("sketch.project"));
    Click(QStringLiteral("sketch.cancel"));
    EXPECT_TRUE(tree->isEnabled());
    ClickInTree("XZ Plane");
    EXPECT_EQ(tree->selectedItems().size(), 1) << "without a sketch, the browser selects as always";
}

TEST_F(DesktopSketchDatumTest, TheOriginComesBeforeAnEdgeAtItsPlace) {
    const auto box = AddBox(40, 30, 10);
    Select(Face(box, up));
    Click(QStringLiteral("startSketchButton"));
    Click(QStringLiteral("sketch.project"));
    ClickAt(0, 0); // A corner of the box
    EXPECT_TRUE(Drawn().curves.empty()) << status;
    ASSERT_EQ(Drawn().points.size(), 1u) << status;
    EXPECT_EQ(Drawn().points[0].source, "origin/center");
    ClickAt(20, 0);
    EXPECT_EQ(Drawn().curves.size(), 1u) << "the edge is there beside the origin";
}

TEST_F(DesktopSketchDatumTest, WorkFeaturesAreClickedInTheSketchAndFollow) {
    const auto plane = AddWork(FeatureType::WorkPlane, "Side", {{param::kPlane, 0.0}, {param::kOffset, 25.0}});
    AddWork(FeatureType::WorkPoint, "Spot", {{param::kDx, -15.0}, {param::kDy, 10.0}});
    StartOn("XY Plane");
    Click(QStringLiteral("sketch.project"));
    ClickAt(25, 12);
    ASSERT_EQ(Drawn().curves.size(), 1u) << status;
    EXPECT_TRUE(SketchEditor::IsDatumLine(Drawn().curves[0]));
    EXPECT_NE(status.find("Side"), std::string::npos) << status;
    ClickAt(-15, 10);
    EXPECT_EQ(Drawn().points.size(), 3u) << status;
    Run("edit.undo");
    EXPECT_EQ(Drawn().points.size(), 2u) << "one step for each";

    // The line can be picked far from the short piece that is kept.
    Canvas()->SetTool(SketchCanvas::Tool::Select);
    ClickAt(25, -14);
    EXPECT_EQ(Canvas()->Selection().curves.size(), 1u);
    Click(QStringLiteral("sketch.finish"));
    FeatureNode side = *session.GetFeature(plane);
    side.parameters[param::kOffset] = 40.0;
    ASSERT_TRUE(session.UpdateFeature(side).ok);
    workspace.RefreshFromDocument();
    DoubleClickInBrowser("Sketch1");
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_NEAR(spark3d::document::GeometryOf(Drawn(), Drawn().curves.at(0)).points[0].u, 40.0, 1.0e-6);
}

TEST_F(DesktopSketchDatumTest, OtherToolsLeaveThemAlone) {
    AddWork(FeatureType::WorkPlane, "Side", {{param::kPlane, 0.0}, {param::kOffset, 25.0}});
    StartOn("XY Plane");
    ClickInTree("XZ Plane");
    EXPECT_TRUE(Drawn().curves.empty());
    ClickAt(25, 12);
    EXPECT_TRUE(Canvas()->Selection().Empty());
}

} // namespace
