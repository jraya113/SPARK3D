#include "desktop_test_fixture.hpp"
#include "sketch_canvas.hpp"

#include <QLineEdit>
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
    DoubleClickInBrowser("Sketch1");
    ASSERT_TRUE(Canvas()->isVisible());
    const auto& constraints = Drawn().constraints;
    const auto width = std::find_if(constraints.begin(), constraints.end(),
                                    [](const auto& c) { return std::abs(c.value - 40.0) < 1.0e-9; });
    ASSERT_NE(width, constraints.end());
    QTimer::singleShot(0, [this]() {
        auto* dialog = OpenDialog();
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
    DoubleClickInBrowser("Sketch1");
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
    DoubleClickInBrowser("Sketch1");
    EXPECT_EQ(Drawn().curves.size(), 4u);

    DrawRect(20, 20, 30, 30);
    Click(QStringLiteral("sketch.cancel"));
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_EQ(session.ListFeatures()[0].sketch->curves.size(), 4u);
}

TEST_F(DesktopSketchTest, ShapeToolsDrawClosedShapes) {
    ClickAndAccept(QStringLiteral("startSketchButton"));
    // Exact places, whatever the size of a pixel is.
    int corners[4] = {};
    auto& editor = Canvas()->Editor();
    ASSERT_EQ(editor.Edit([&]() -> std::string {
        const Vec2 at[4] = {{-40, 0}, {-20, 0}, {20, 0}, {40, 0}};
        for (int i = 0; i < 4; ++i) {
            corners[i] = editor.AddPoint(at[i]);
        }
        return {};
    }), "");
    Canvas()->FitAll();
    const auto curves = [&]() { return Drawn().curves.size(); };

    ClickAndAccept(QStringLiteral("sketch.polygon"), {{"sides", 5}});
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Polygon);
    ClickAt(-40, 0);
    ClickAt(-40, 12);
    EXPECT_EQ(curves(), 6u); // With the circle around it
    // The center is tied to the point that was clicked.
    ASSERT_EQ(editor.MovePoint(corners[0], {-42, 0}), "") << status;
    editor.EndMove();
    const auto& circle = Drawn().curves.front();
    EXPECT_NEAR(spark3d::document::GeometryOf(Drawn(), circle).points[0].u,
                spark3d::document::FindPoint(Drawn(), corners[0])->at.u, 1.0e-6);
    EXPECT_NEAR(spark3d::document::GeometryOf(Drawn(), circle).points[0].u, -42, 0.1);
    EXPECT_TRUE(spark3d::document::IsClosedProfile(Drawn()));

    Click(QStringLiteral("sketch.slot"));
    ClickAt(20, 0);
    ClickAt(40, 0);
    ClickAt(30, 5);
    EXPECT_EQ(curves(), 11u);
    EXPECT_TRUE(spark3d::document::IsClosedProfile(Drawn()));

    Click(QStringLiteral("sketch.ellipse"));
    ClickAt(-20, 0);
    ClickAt(-10, 0);
    ClickAt(-20, 6);
    ASSERT_EQ(curves(), 12u);
    EXPECT_NEAR(Drawn().curves.back().radius, 6.0, 0.3);

    Click(QStringLiteral("sketch.arc3"));
    ClickAt(-10, 15);
    ClickAt(10, 15);
    ClickAt(0, 20);
    ASSERT_EQ(curves(), 13u);
    EXPECT_EQ(Drawn().curves.back().kind, spark3d::kernel::SketchCurveKind::Arc);
    EXPECT_FALSE(spark3d::document::IsClosedProfile(Drawn()));

    Click(QStringLiteral("sketch.construction"));
    ClickAt(-10, 16);
    ClickAt(10, 16);
    ClickAt(0, 24);
    ASSERT_EQ(curves(), 14u);
    EXPECT_TRUE(Drawn().curves.back().construction);
}

TEST_F(DesktopSketchTest, CornersAreRoundedAndCut) {
    ClickAndAccept(QStringLiteral("startSketchButton"));
    DrawRect(-20, -10, 20, 10);
    const auto corner = [&](std::size_t line) {
        return spark3d::document::FindPoint(Drawn(), Drawn().curves.at(line).points[0])->at;
    };
    // First the corner that is selected, then the ones that are clicked.
    const Vec2 first = corner(0);
    const Vec2 second = corner(2);
    ClickAt(first.u, first.v);
    ClickAndAccept(QStringLiteral("sketch.fillet"), {{"size", 3}});
    EXPECT_EQ(Drawn().curves.size(), 5u) << status;
    ClickAndAccept(QStringLiteral("sketch.chamfer"), {{"size", 2}});
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Chamfer);
    ClickAt(second.u, second.v);
    EXPECT_EQ(Drawn().curves.size(), 6u) << status;
    EXPECT_TRUE(spark3d::document::IsClosedProfile(Drawn()));
    ClickAt(0, 0); // Nothing is there.
    EXPECT_NE(status.find("corner"), std::string::npos) << status;
    EXPECT_EQ(Drawn().curves.size(), 6u);
}

TEST_F(DesktopSketchTest, TextBecomesASolidAndCanBeChanged) {
    ClickAndAccept(QStringLiteral("startSketchButton"));
    Click(QStringLiteral("sketch.text"));
    const auto enter = [&](const char* words, double height, const std::function<void()>& open) {
        bool sawPanel = false;
        QTimer::singleShot(0, [&]() {
            auto* panel = OpenDialog();
            ASSERT_NE(panel, nullptr);
            sawPanel = true;
            panel->findChild<QLineEdit*>(QStringLiteral("text"))->setText(QString::fromLatin1(words));
            Accept(*panel, {{"height", height}});
        });
        open();
        EXPECT_TRUE(sawPanel);
    };
    enter("HI", 10, [&]() { ClickAt(0, 0); });
    ASSERT_EQ(Drawn().texts.size(), 1u) << status;
    double top = 0.0;
    for (const auto& curve : Drawn().texts[0].outlines) {
        if (curve.kind == spark3d::kernel::SketchCurveKind::Line) {
            top = std::max(top, curve.points[0].v);
        }
    }
    EXPECT_NEAR(top, 10.0, 0.1); // The H is as tall as asked for.
    EXPECT_TRUE(spark3d::document::IsClosedProfile(Drawn()));

    Canvas()->SetTool(SketchCanvas::Tool::Select);
    enter("HOB", 10, [&]() {
        QTest::mouseDClick(Canvas(), Qt::LeftButton, {}, Canvas()->ToScreen({4, 5}).toPoint());
    });
    ASSERT_EQ(Drawn().texts.size(), 1u);
    EXPECT_EQ(Drawn().texts[0].text, "HOB");
    Click(QStringLiteral("sketch.finish"));
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 2}});
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    EXPECT_GT(Volume(LastBody()), 20.0);
}

TEST_F(DesktopSketchTest, PointsAloneMakeASketchForHoles) {
    const auto box = AddBox(60, 60, 20);
    Select(Face(box, {0, 0, 1}));
    Click(QStringLiteral("startSketchButton"));
    Click(QStringLiteral("sketch.point"));
    ClickAt(-10, 0);
    ClickAt(10, 0);
    ASSERT_EQ(Drawn().points.size(), 2u);
    Click(QStringLiteral("sketch.finish"));
    ASSERT_EQ(session.ListFeatures().size(), 2u) << status;
    EXPECT_NE(status.find("Hole"), std::string::npos) << status;
}

TEST_F(DesktopSketchTest, DimensionsTakeFormulasAndFollowParameters) {
    session.SetSketchSolver(spark3d::sketch::SolveConstraints); // The shell window does this.
    ASSERT_TRUE(session.SetGlobalParameter("width", "40").ok);
    ClickAndAccept(QStringLiteral("startSketchButton"));
    DrawRect(-20, -10, 20, 10);
    const auto type = [&](const QString& formula) {
        return [this, formula](QDialog& panel) {
            auto* value = panel.findChild<QDoubleSpinBox*>(QStringLiteral("value"));
            value->findChild<QLineEdit*>()->setText(formula);
            Accept(panel);
        };
    };
    ClickAt(0, -10);
    ClickAndUse(QStringLiteral("sketch.dimension"), type(QStringLiteral("width / 2")));
    EXPECT_TRUE(Error().empty()) << Error();
    const auto side = spark3d::document::GeometryOf(Drawn(), Drawn().curves.at(1)).points;
    Dimension(side[0].u, 0.5 * (side[0].v + side[1].v), 10);
    Click(QStringLiteral("sketch.finish"));
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 5}});
    EXPECT_NEAR(Volume(LastBody()), 20.0 * 10.0 * 5.0, 1.0e-3);
    const auto widened = session.SetGlobalParameter("width", "60");
    ASSERT_TRUE(widened.ok) << widened.error;
    EXPECT_NEAR(Volume(LastBody()), 30.0 * 10.0 * 5.0, 1.0e-3);
}

TEST_F(DesktopSketchTest, AChangeThatBreaksTheSolidIsAskedAbout) {
    FinishRect();
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 5}});
    DoubleClickInBrowser("Sketch1");
    Canvas()->SetTool(SketchCanvas::Tool::Select);
    const auto side = spark3d::document::GeometryOf(Drawn(), Drawn().curves.at(1)).points;
    ClickAt(side[0].u, 0.5 * (side[0].v + side[1].v) + 2.0);
    Run("sketch.delete"); // The profile is open now.
    ASSERT_EQ(Drawn().curves.size(), 3u) << status;
    Answer(QMessageBox::Cancel);
    Click(QStringLiteral("sketch.finish"));
    EXPECT_TRUE(Canvas()->isVisible());
    Answer(QMessageBox::Yes);
    Click(QStringLiteral("sketch.finish"));
    EXPECT_FALSE(Canvas()->isVisible());
    EXPECT_FALSE(session.ListFeatures().back().error.empty());
}

} // namespace
