#include "desktop_test_fixture.hpp"
#include "sketch_canvas.hpp"

#include <QTabWidget>

namespace {

using spark3d::document::SketchConstraintKind;
using spark3d::kernel::Vec2;
using spark3d::ui::desktop::SketchCanvas;

class DesktopSketchTest : public DesktopWorkspaceTest {
protected:
    DesktopSketchTest() {
        workspace.resize(1200, 800);
        workspace.show();
    }

    SketchCanvas* Canvas() { return workspace.findChild<SketchCanvas*>(QStringLiteral("sketchCanvas")); }
    const spark3d::document::SketchData& Drawn() { return Canvas()->Editor().Data(); }

    void ClickAt(double u, double v) {
        QTest::mouseClick(Canvas(), Qt::LeftButton, {}, Canvas()->ToScreen({u, v}).toPoint());
    }

    void DrawRect(double left, double bottom, double right, double top) {
        Click(QStringLiteral("sketch.rect"));
        ClickAt(left, bottom);
        ClickAt(right, top);
        Click(QStringLiteral("sketch.rect"));
        Canvas()->SetTool(SketchCanvas::Tool::Select);
    }

    /// Gives the selection an exact size, because clicks land on whole pixels.
    void Dimension(double u, double v, double size) {
        Canvas()->ClearSelection();
        ClickAt(u, v);
        ClickAndAccept(QStringLiteral("sketch.dimension"), {{"value", size}});
        EXPECT_TRUE(Error().empty()) << Error();
    }

    /// A finished sketch in the XY plane with one rectangle of exactly 40 by 20 mm.
    void FinishRect() {
        ClickAndAccept(QStringLiteral("startSketchButton"));
        ASSERT_NE(Canvas(), nullptr) << status;
        DrawRect(-20, -10, 20, 10);
        Dimension(0, -10, 40);
        const auto side = Drawn().curves.at(1);
        const auto mid = spark3d::document::GeometryOf(Drawn(), side).points;
        Dimension(mid[0].u, 0.5 * (mid[0].v + mid[1].v), 20);
        Click(QStringLiteral("sketch.finish"));
        ASSERT_TRUE(Error().empty()) << Error();
    }

    void DoubleClickInBrowser(const std::string& text) {
        auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
        const auto items =
            browser->findItems(QString::fromStdString(text), Qt::MatchContains | Qt::MatchRecursive);
        ASSERT_FALSE(items.isEmpty()) << text;
        emit browser->itemDoubleClicked(items.front(), 0);
    }
};

TEST_F(DesktopSketchTest, SketchInAnEmptyPartBecomesASolid) {
    FinishRect();
    ASSERT_EQ(session.ListFeatures().size(), 1u);
    EXPECT_EQ(session.ListFeatures()[0].type, FeatureType::Sketch);
    EXPECT_FALSE(Canvas()->isVisible());

    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 5}});
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    EXPECT_NEAR(Volume(LastBody()), 40.0 * 20.0 * 5.0, 1.0e-6);
}

TEST_F(DesktopSketchTest, EditingASketchChangesTheSolid) {
    FinishRect();
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 5}});
    DoubleClickInBrowser("(Sketch)");
    ASSERT_TRUE(Canvas()->isVisible());
    const auto& constraints = Drawn().constraints;
    const auto width = std::find_if(constraints.begin(), constraints.end(),
                                    [](const auto& c) { return std::abs(c.value - 40.0) < 1.0e-9; });
    ASSERT_NE(width, constraints.end());
    QTimer::singleShot(0, []() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        dialog->findChild<QDoubleSpinBox*>(QStringLiteral("value"))->setValue(60);
        dialog->accept();
    });
    emit Canvas()->DimensionActivated(width->id);
    Click(QStringLiteral("sketch.finish"));
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_NEAR(Volume(LastBody()), 60.0 * 20.0 * 5.0, 1.0e-6);
    Run("edit.undo");
    EXPECT_NEAR(Volume(LastBody()), 40.0 * 20.0 * 5.0, 1.0e-6);
}

TEST_F(DesktopSketchTest, SketchOnAFaceCutsThatBody) {
    const auto box = AddBox(60, 60, 20);
    Select(Face(box, up));
    Click(QStringLiteral("startSketchButton"));
    ASSERT_NE(Canvas(), nullptr) << status;
    Click(QStringLiteral("sketch.circle"));
    ClickAt(30, 30);
    ClickAt(40, 30);
    Canvas()->SetTool(SketchCanvas::Tool::Select);
    ASSERT_EQ(Drawn().curves.size(), 1u);
    const double radius = Drawn().curves[0].radius;
    EXPECT_NEAR(radius, 10.0, 0.5);
    Dimension(30 + radius, 30, 20); // The diameter
    Click(QStringLiteral("sketch.finish"));
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"operation", 2}, {"distance", 5}});
    ExpectAdded(FeatureType::ExtrudeSketch, 3);
    EXPECT_NEAR(Volume(box), 60.0 * 60.0 * 20.0 - kPi * 100.0 * 5.0, 1.0e-3);
    EXPECT_EQ(session.ListBodies().size(), 1u);
}

TEST_F(DesktopSketchTest, RevolveTurnsTheSketchAroundALine) {
    FinishRect();
    // Entry 2 is the first line of the sketch, its bottom side of 40 mm.
    ClickAndAccept(QStringLiteral("revolveButton"), {{"axis", 2}, {"angle", 180}});
    ExpectAdded(FeatureType::RevolveSketch, 2);
    EXPECT_NEAR(Volume(LastBody()), 0.5 * kPi * 20.0 * 20.0 * 40.0, 1.0e-3);
}

TEST_F(DesktopSketchTest, ConstraintButtonsChangeTheGeometry) {
    ClickAndAccept(QStringLiteral("startSketchButton"));
    Click(QStringLiteral("sketch.line"));
    ClickAt(-30, 0);
    ClickAt(-5, 15);
    Canvas()->CancelTool();
    ClickAt(5, 0);
    ClickAt(30, 25);
    Canvas()->SetTool(SketchCanvas::Tool::Select);
    ASSERT_EQ(Drawn().curves.size(), 2u);
    const auto direction = [this](int i) {
        const auto ends = spark3d::document::GeometryOf(Drawn(), Drawn().curves[static_cast<std::size_t>(i)]).points;
        return std::atan2(ends[1].v - ends[0].v, ends[1].u - ends[0].u);
    };
    const auto pick = [this](int i) {
        const auto ends = spark3d::document::GeometryOf(Drawn(), Drawn().curves[static_cast<std::size_t>(i)]).points;
        ClickAt(0.5 * (ends[0].u + ends[1].u), 0.5 * (ends[0].v + ends[1].v));
    };
    pick(0);
    pick(1);
    Click(QStringLiteral("sketch.parallel"));
    EXPECT_NEAR(direction(0), direction(1), 1.0e-9) << Error();
    pick(0);
    Click(QStringLiteral("sketch.horiz"));
    EXPECT_NEAR(std::sin(direction(0)), 0.0, 1.0e-9) << Error();
    EXPECT_NEAR(std::sin(direction(1)), 0.0, 1.0e-9);
    Run("edit.undo"); // Undo belongs to the sketch while it is open.
    EXPECT_GT(std::abs(std::sin(direction(0))), 0.1);
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(DesktopSketchTest, ChangeAndPatternButtonsChangeTheSketch) {
    ClickAndAccept(QStringLiteral("startSketchButton"));
    DrawRect(-10, -10, 10, 10);
    const auto pickBottom = [this]() {
        Canvas()->ClearSelection();
        ClickAt(3, -10);
    };
    const auto curves = [this]() { return Drawn().curves.size(); };
    ASSERT_EQ(curves(), 4u);
    pickBottom();
    ClickAndAccept(QStringLiteral("sketch.offset"), {{"distance", 4}});
    EXPECT_EQ(curves(), 8u) << Error();
    pickBottom();
    ClickAndAccept(QStringLiteral("sketch.pattern_rect"), {{"countX", 3}, {"spacingX", 30}});
    EXPECT_EQ(curves(), 10u) << Error();
    pickBottom();
    ClickAndAccept(QStringLiteral("sketch.pattern_circ"), {{"count", 4}});
    EXPECT_EQ(curves(), 13u) << Error();
    pickBottom();
    ClickAndAccept(QStringLiteral("sketch.move"), {{"y", -30}, {"copy", 1}});
    EXPECT_EQ(curves(), 14u) << Error();
    pickBottom();
    ClickAndAccept(QStringLiteral("sketch.rotate"), {{"angle", 45}, {"copy", 1}});
    EXPECT_EQ(curves(), 15u) << Error();
    pickBottom();
    Click(QStringLiteral("sketch.construction"));
    EXPECT_TRUE(std::any_of(Drawn().curves.begin(), Drawn().curves.end(), [](const auto& c) { return c.construction; }));
}

TEST_F(DesktopSketchTest, ToolsWithoutASelectionSayWhatTheyNeed) {
    ClickAndAccept(QStringLiteral("startSketchButton"));
    for (const char* name : {"sketch.dimension", "sketch.offset", "sketch.move", "sketch.rotate", "sketch.pattern_rect",
                             "sketch.pattern_circ", "sketch.mirror", "sketch.coincident", "sketch.parallel",
                             "sketch.perp", "sketch.tangent", "sketch.concentric", "sketch.equal", "sketch.horiz",
                             "sketch.vert", "sketch.symmetric"}) {
        Click(QString::fromLatin1(name));
        EXPECT_NE(Error().find("elect"), std::string::npos) << name << ": " << Error();
        EXPECT_FALSE(Canvas()->Editor().CanUndo()) << name;
    }
}

TEST_F(DesktopSketchTest, ProjectedEdgesFollowTheModel) {
    const auto box = AddBox(40, 40, 10);
    Select(Face(box, up));
    Click(QStringLiteral("startSketchButton"));
    Click(QStringLiteral("sketch.project"));
    ClickAt(40, 20);
    ASSERT_EQ(Drawn().curves.size(), 1u) << status;
    EXPECT_TRUE(Drawn().curves[0].fixed);
    Click(QStringLiteral("sketch.finish"));
    ASSERT_TRUE(session.PushPullFace(box, Face(box, {1, 0, 0}), 15).ok);
    workspace.RefreshFromDocument();
    DoubleClickInBrowser("(Sketch)");
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_NEAR(spark3d::document::GeometryOf(Drawn(), Drawn().curves[0]).points[0].u, 55.0, 1.0e-6);
}

TEST_F(DesktopSketchTest, TheModelIsOutOfReachWhileSketching) {
    AddBox(20, 20, 20);
    ClickAndAccept(QStringLiteral("startSketchButton"));
    EXPECT_FALSE(workspace.findChild<QToolButton*>(QStringLiteral("boxButton"))->isEnabled());
    Run("model.shell");
    EXPECT_NE(status.find("Finish the sketch"), std::string::npos) << status;
    EXPECT_FALSE(workspace.findChild<QAction*>(QStringLiteral("model.delete_heal"))->isEnabled());

    // Esc stops the tool first, and only then closes the sketch.
    workspace.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&workspace));
    QTest::keyClick(Canvas(), Qt::Key_L);
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Line);
    QTest::keyClick(Canvas(), Qt::Key_Escape);
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Select);
    EXPECT_TRUE(Canvas()->isVisible());
    QTest::keyClick(Canvas(), Qt::Key_Escape);
    EXPECT_FALSE(Canvas()->isVisible());
    EXPECT_EQ(session.ListFeatures().size(), 1u); // An empty sketch adds nothing.
    EXPECT_TRUE(workspace.findChild<QToolButton*>(QStringLiteral("boxButton"))->isEnabled());
    EXPECT_FALSE(workspace.findChild<QToolButton*>(QStringLiteral("sketch.line"))->isEnabled());
    Run("sketch.line");
    EXPECT_NE(status.find("Start a sketch"), std::string::npos) << status;
}

TEST_F(DesktopSketchTest, AnOpenSketchIsSavedOrAskedAbout) {
    ClickAndAccept(QStringLiteral("startSketchButton"));
    EXPECT_FALSE(workspace.IsModified());
    DrawRect(-10, -10, 10, 10);
    EXPECT_TRUE(workspace.IsModified());
    EXPECT_EQ(title.back(), '*');

    Answer(QMessageBox::Cancel);
    Run("file.new");
    EXPECT_TRUE(Canvas()->isVisible());
    ASSERT_EQ(Drawn().curves.size(), 4u);

    const QString path = folder.filePath(QStringLiteral("sketch.spark3d"));
    PickFile(path);
    Run("file.save");
    EXPECT_FALSE(workspace.IsModified()) << status;
    ASSERT_EQ(session.ListFeatures().size(), 1u);
    Run("file.new");
    EXPECT_TRUE(session.ListFeatures().empty());
    ASSERT_TRUE(workspace.OpenFile(path)) << status;
    DoubleClickInBrowser("(Sketch)");
    EXPECT_EQ(Drawn().curves.size(), 4u);

    DrawRect(20, 20, 30, 30);
    Click(QStringLiteral("sketch.cancel"));
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_EQ(session.ListFeatures()[0].sketch->curves.size(), 4u);
}

} // namespace
