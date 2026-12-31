#include "desktop_test_fixture.hpp"

#include "spark3d/document/length_unit.hpp"
#include "sketch_canvas.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QComboBox>
#include <QFile>
#include <QImage>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QTabWidget>
#include <QTemporaryDir>

#include <numbers>

#include <vtkGenericOpenGLRenderWindow.h>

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

    /// Clicks a row of the model browser, and lets the program answer.
    void ClickRow(const std::string& name) {
        auto* row = Row(name);
        ASSERT_NE(row, nullptr) << name;
        emit row->treeWidget()->itemClicked(row, 0);
        QCoreApplication::processEvents();
    }

    /// Presses the button first and picks the plane in the browser afterwards.
    void StartOn(const std::string& plane) {
        Click(QStringLiteral("startSketchButton"));
        EXPECT_EQ(OpenDialog(), nullptr);
        ClickRow(plane);
    }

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

    void DrawLine(const Vec2& from, const Vec2& to) {
        Canvas()->SetTool(SketchCanvas::Tool::Line);
        ClickAt(from.u, from.v);
        ClickAt(to.u, to.v);
        Canvas()->CancelTool();
        Canvas()->SetTool(SketchCanvas::Tool::Select);
    }

    std::vector<Vec2> Ends(int curve) {
        return spark3d::document::GeometryOf(Drawn(), Drawn().curves.at(static_cast<std::size_t>(curve))).points;
    }

    double Direction(int curve) {
        const auto ends = Ends(curve);
        return std::atan2(ends[1].v - ends[0].v, ends[1].u - ends[0].u);
    }

    /// Clicks a line at a third of its length, because its middle is a place of its own.
    void ClickCurve(int curve) {
        const auto ends = Ends(curve);
        ClickAt((2.0 * ends[0].u + ends[1].u) / 3.0, (2.0 * ends[0].v + ends[1].v) / 3.0);
    }

    QLineEdit* SizeBox() { return Canvas()->findChild<QLineEdit*>(QStringLiteral("sketchSize")); }

    /// Clicks where a dimension goes and types its size into the box that opens there.
    void PlaceSize(double u, double v, const char* text) {
        ClickAt(u, v);
        ASSERT_NE(SizeBox(), nullptr) << status;
        ASSERT_TRUE(SizeBox()->isVisibleTo(&workspace)) << status;
        SizeBox()->selectAll();
        QTest::keyClicks(SizeBox(), QString::fromLatin1(text));
        QTest::keyClick(SizeBox(), Qt::Key_Return);
        EXPECT_FALSE(SizeBox()->isVisibleTo(&workspace)) << status;
    }

    void HoverAt(double u, double v) { QTest::mouseMove(Canvas(), Canvas()->ToScreen({u, v}).toPoint()); }

    void Type(const char* text) { QTest::keyClicks(Canvas(), QString::fromLatin1(text)); }

    /// Gives the selection an exact size, because clicks land on whole pixels.
    void Dimension(double u, double v, double size) {
        Canvas()->ClearSelection();
        ClickAt(u, v);
        ClickAndAccept(QStringLiteral("sketch.dimension"), {{"value", size}});
        EXPECT_TRUE(Error().empty()) << Error();
    }

    /// A finished sketch in the XY plane with one rectangle of exactly 40 by 20 mm.
    void FinishRect() {
        StartOn("XY Plane");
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

TEST_F(DesktopSketchTest, AMeshSectionBecomesLinesAndArcs) {
    AddBody(FeatureType::Cylinder, "Post", {{spark3d::document::param::kRadius, 10.0}, {spark3d::document::param::kHeight, 20.0}}, 10.0);
    Select(LastBody());
    ClickAndAccept(QStringLiteral("solidToMeshButton"));
    ASSERT_TRUE(Error().empty()) << Error();
    StartOn("XZ Plane");
    ASSERT_NE(Canvas(), nullptr);
    ClickAndAccept(QStringLiteral("sketch.mesh_section"));
    EXPECT_EQ(Drawn().curves.size(), 4U) << "a post cut along its axis is a rectangle";
}

TEST_F(DesktopSketchTest, SketchInAnEmptyPartBecomesASolid) {
    FinishRect();
    ASSERT_EQ(session.ListFeatures().size(), 1u);
    EXPECT_EQ(session.ListFeatures()[0].type, FeatureType::Sketch);
    EXPECT_FALSE(Canvas()->isVisible());

    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 5}});
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    EXPECT_NEAR(Volume(LastBody()), 40.0 * 20.0 * 5.0, 1.0e-6);
}

TEST_F(DesktopSketchTest, ADimensionStartsAtTheOrigin) {
    StartOn("XY Plane");
    ASSERT_NE(Canvas(), nullptr) << status;
    Click(QStringLiteral("sketch.point"));
    ClickAt(30, 20);
    Canvas()->SetTool(SketchCanvas::Tool::Select);
    Canvas()->ClearSelection();
    Canvas()->SetTool(SketchCanvas::Tool::Dimension);
    ClickAt(0, 0);
    ClickAt(30, 20);
    PlaceSize(15, -15, "25");
    const auto& all = Drawn().constraints;
    EXPECT_TRUE(std::any_of(all.begin(), all.end(), [](const auto& each) { return each.value == 25.0; })) << status;
}

TEST_F(DesktopSketchTest, ASelectedPlaneIsWhereTheSketchStarts) {
    ClickRow("XZ Plane");
    EXPECT_EQ(Canvas(), nullptr);
    Click(QStringLiteral("startSketchButton"));
    ASSERT_NE(Canvas(), nullptr) << status;
    ASSERT_TRUE(Canvas()->isVisible());
    Click(QStringLiteral("sketch.point"));
    ClickAt(5, 5);
    Click(QStringLiteral("sketch.finish"));
    ASSERT_EQ(session.ListFeatures().size(), 1u);
    EXPECT_NEAR(std::abs(session.ListFeatures()[0].plane.normal.y), 1.0, 1.0e-9);
}

TEST_F(DesktopSketchTest, TheButtonAsksForAPlaneInTheView) {
    AddBox(60, 60, 20);
    auto* view = new spark3d::viewport::ViewportWidget;
    workspace.AttachViewport(view);
    view->hide();
    view->renderWindow()->SetSize(1000, 600);
    view->SyncDocument(session);
    Click(QStringLiteral("startSketchButton"));
    EXPECT_EQ(OpenDialog(), nullptr);
    EXPECT_TRUE(view->IsDatumDrawn("origin/xz"));
    EXPECT_NE(status.find("Esc"), std::string::npos) << status;
    EXPECT_EQ(view->CurrentSelectionFilter(), spark3d::viewport::SelectionFilter::Faces);

    // Another command, or the same button again, stops asking.
    Click(QStringLiteral("startSketchButton"));
    EXPECT_FALSE(view->IsDatumDrawn("origin/xz"));
    Click(QStringLiteral("startSketchButton"));
    Run("edit.undo");
    EXPECT_FALSE(view->IsDatumDrawn("origin/xz"));
    EXPECT_EQ(view->CurrentSelectionFilter(), spark3d::viewport::SelectionFilter::Everything);
    Run("edit.redo");

    Click(QStringLiteral("startSketchButton"));
    emit view->DatumPicked("origin/yz");
    QCoreApplication::processEvents();
    ASSERT_NE(Canvas(), nullptr) << status;
    EXPECT_TRUE(Canvas()->isVisible());
    EXPECT_FALSE(view->IsDatumDrawn("origin/xz"));
    Click(QStringLiteral("sketch.cancel"));

    Click(QStringLiteral("startSketchButton"));
    Select(Face(LastBody(), up)); // A click on the part
    QCoreApplication::processEvents();
    EXPECT_TRUE(Canvas()->isVisible()) << status;
    Click(QStringLiteral("sketch.cancel"));
}

TEST_F(DesktopSketchTest, ASketchOpensBesideARoundFace) {
    FeatureNode cylinder;
    cylinder.type = FeatureType::Cylinder;
    cylinder.parameters = {{"radius", 10}, {"height", 20}};
    ASSERT_TRUE(session.AddFeature(cylinder).ok);
    workspace.RefreshFromDocument();
    Select(RoundFace(LastBody()));
    Click(QStringLiteral("startSketchButton"));
    ASSERT_NE(Canvas(), nullptr) << status;
    EXPECT_TRUE(Canvas()->isVisible());
}

TEST_F(DesktopSketchTest, ACurvedFaceIsRefusedAndAnotherOneAskedFor) {
    const auto box = AddBox(20, 20, 20);
    FeatureNode ball;
    ball.type = FeatureType::Sphere;
    ball.origin = {60, 0, 0};
    ball.parameters = {{"radius", 10}};
    ASSERT_TRUE(session.AddFeature(ball).ok);
    workspace.RefreshFromDocument();
    Select(session.ListFaces(LastBody()).front().id);
    Click(QStringLiteral("startSketchButton"));
    EXPECT_NE(Error().find("not flat"), std::string::npos) << Error();
    EXPECT_EQ(Canvas(), nullptr);
    Select(Face(box, up));
    QCoreApplication::processEvents();
    ASSERT_NE(Canvas(), nullptr) << status;
    EXPECT_TRUE(Canvas()->isVisible());
}

TEST_F(DesktopSketchTest, PlanesAndAxesAreShownAndHiddenInTheBrowser) {
    const auto choose = [this](const std::string& row, const QString& entry) {
        auto* tree = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
        auto* item = Row(row);
        ASSERT_NE(item, nullptr) << row;
        if (item->parent()) {
            item->parent()->setExpanded(true);
        }
        QTimer::singleShot(0, [&]() {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            ASSERT_NE(menu, nullptr);
            for (auto* action : menu->actions()) {
                if (action->text() == entry) {
                    action->trigger();
                }
            }
            menu->close();
        });
        emit tree->customContextMenuRequested(tree->visualItemRect(item).center());
    };
    using spark3d::document::IsDatumShown;
    choose("XZ Plane", QStringLiteral("Visibility"));
    EXPECT_TRUE(IsDatumShown(session, "origin/xz"));
    choose("Z Axis", QStringLiteral("Visibility"));
    EXPECT_FALSE(IsDatumShown(session, "origin/z"));
    EXPECT_TRUE(IsDatumShown(session, "origin/x"));
    choose("Origin", QStringLiteral("Show All"));
    EXPECT_TRUE(IsDatumShown(session, "origin/z"));
    EXPECT_TRUE(IsDatumShown(session, "origin/xy"));
    choose("Origin", QStringLiteral("Hide Planes"));
    EXPECT_FALSE(IsDatumShown(session, "origin/xy"));
    EXPECT_TRUE(IsDatumShown(session, "origin/x"));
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
    StartOn("XY Plane");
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
    StartOn("XY Plane");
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
    StartOn("XY Plane");
    for (const char* name : {"sketch.offset", "sketch.move", "sketch.rotate", "sketch.pattern_rect",
                             "sketch.pattern_circ", "sketch.mirror"}) {
        Click(QString::fromLatin1(name));
        EXPECT_NE(Error().find("elect"), std::string::npos) << name << ": " << Error();
        EXPECT_FALSE(Canvas()->Editor().CanUndo()) << name;
    }
    for (const char* name : {"sketch.coincident", "sketch.collinear", "sketch.concentric", "sketch.fix", "sketch.parallel",
                             "sketch.perp", "sketch.horiz", "sketch.vert", "sketch.tangent", "sketch.symmetric",
                             "sketch.equal", "sketch.midpoint"}) {
        Click(QString::fromLatin1(name));
        EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Constrain) << name;
        EXPECT_EQ(status.find("Click"), 0u) << name << ": " << status;
        EXPECT_TRUE(Error().empty()) << name << ": " << Error();
        EXPECT_TRUE(workspace.findChild<QToolButton*>(QString::fromLatin1(name))->isChecked()) << name;
    }
    Click(QStringLiteral("sketch.dimension"));
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Dimension);
    EXPECT_FALSE(Canvas()->Editor().CanUndo());
}

TEST_F(DesktopSketchTest, AConstraintTakesTheLinesThatAreClickedAfterIt) {
    StartOn("XY Plane");
    DrawLine({-30, 5}, {-5, 10}); // Flat, so that it stays long when it is made level
    DrawLine({5, 5}, {30, 15});
    Click(QStringLiteral("sketch.parallel"));
    ClickCurve(0);
    EXPECT_TRUE(Error().empty()) << Error();
    ClickCurve(1);
    EXPECT_NEAR(Direction(0), Direction(1), 1.0e-9) << Error();
    EXPECT_TRUE(Canvas()->Selection().Empty());
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Constrain); // For the next pair

    // Another constraint can follow at once, and one line is enough for this one.
    Click(QStringLiteral("sketch.horiz"));
    ClickCurve(0);
    EXPECT_NEAR(std::sin(Direction(1)), 0.0, 1.0e-9) << Error();
    // Two new lines, because the ones above may have become too short to click between their ends.
    DrawLine({-30, -25}, {-5, -20});
    DrawLine({5, -25}, {30, -12});
    Click(QStringLiteral("sketch.collinear"));
    ClickCurve(2);
    ClickCurve(3);
    const auto first = Ends(2);
    const Vec2 along{first[1].u - first[0].u, first[1].v - first[0].v};
    for (const auto& end : Ends(3)) {
        EXPECT_NEAR((end.u - first[0].u) * along.v - (end.v - first[0].v) * along.u, 0.0, 1.0e-6) << Error();
    }
}

TEST_F(DesktopSketchTest, ADimensionTakesWhatIsClickedAfterIt) {
    StartOn("XY Plane");
    DrawLine({-30, 5}, {-5, 20});
    Click(QStringLiteral("sketch.dimension"));
    ClickCurve(0);
    EXPECT_TRUE(Drawn().constraints.empty());
    PlaceSize(-35, 25, "33"); // Beside the box around the line, so along the line
    const auto length = [this]() {
        const auto ends = Ends(0);
        return std::hypot(ends[1].u - ends[0].u, ends[1].v - ends[0].v);
    };
    EXPECT_NEAR(length(), 33.0, 1.0e-6) << status;
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Dimension);

    // Above the line it measures the width, and beside it the height.
    ClickCurve(0);
    auto ends = Ends(0);
    PlaceSize(0.5 * (ends[0].u + ends[1].u), 32, "2*10");
    ends = Ends(0);
    EXPECT_EQ(Drawn().constraints.back().kind, SketchConstraintKind::HorizontalDistance);
    EXPECT_EQ(Drawn().constraints.back().formula, "2*10");
    EXPECT_NEAR(std::abs(ends[1].u - ends[0].u), 20.0, 1.0e-6) << status;
    EXPECT_NEAR(length(), 33.0, 1.0e-6);

    // The height follows from both, so this dimension only shows it, and no box opens.
    ClickCurve(0);
    ends = Ends(0);
    ClickAt(8, 0.5 * (ends[0].v + ends[1].v));
    ASSERT_TRUE(Drawn().constraints.back().driven) << status;
    EXPECT_EQ(Drawn().constraints.back().kind, SketchConstraintKind::VerticalDistance);
    EXPECT_NEAR(Drawn().constraints.back().value, std::sqrt(33.0 * 33.0 - 400.0), 1.0e-6);
    EXPECT_FALSE(SizeBox()->isVisibleTo(&workspace));
}

TEST_F(DesktopSketchTest, TheBoxOfADimensionCanBeLeftAndOpenedAgain) {
    StartOn("XY Plane");
    DrawLine({-30, 5}, {-5, 5});
    const double before = Ends(0)[1].u - Ends(0)[0].u;
    Click(QStringLiteral("sketch.dimension"));
    ClickCurve(0);
    ClickAt(-20, 15);
    ASSERT_NE(SizeBox(), nullptr);
    ASSERT_TRUE(SizeBox()->isVisibleTo(&workspace)) << status;
    SizeBox()->selectAll();
    QTest::keyClicks(SizeBox(), QStringLiteral("nothing"));
    QTest::keyClick(SizeBox(), Qt::Key_Return);
    EXPECT_NE(status.find("not a size"), std::string::npos) << status;
    EXPECT_TRUE(Canvas()->CancelTool());
    EXPECT_FALSE(SizeBox()->isVisibleTo(&workspace));
    EXPECT_NEAR(Ends(0)[1].u - Ends(0)[0].u, before, 1.0e-9);
    EXPECT_EQ(Drawn().constraints.size(), 2u); // Level, and the length

    Canvas()->SetTool(SketchCanvas::Tool::Select);
    Canvas()->DoubleTap(Canvas()->ToScreen({-20, 15}));
    ASSERT_TRUE(SizeBox()->isVisibleTo(&workspace));
    SizeBox()->selectAll();
    QTest::keyClicks(SizeBox(), QStringLiteral("12,5 mm"));
    QTest::keyClick(SizeBox(), Qt::Key_Return);
    EXPECT_NEAR(std::abs(Ends(0)[1].u - Ends(0)[0].u), 12.5, 1.0e-6) << status;

    // Its text can be dragged away.
    const auto place = Drawn().constraints.back().place;
    const auto middle = 0.5 * (Ends(0)[0].u + Ends(0)[1].u);
    const auto from = Canvas()->ToScreen({middle + place.u, Ends(0)[0].v + place.v});
    Canvas()->DragStart(from);
    Canvas()->DragMove(from + QPointF(0, 60));
    Canvas()->DragEnd(from + QPointF(0, 60));
    EXPECT_LT(Drawn().constraints.back().place.v, place.v - 1.0);
    Run("edit.undo");
    EXPECT_NEAR(Drawn().constraints.back().place.v, place.v, 1.0e-9);
}

TEST_F(DesktopSketchTest, CenterlinesAndDrivenDimensionsAreDrawnAndToggled) {
    StartOn("XY Plane");
    Click(QStringLiteral("sketch.centerline"));
    DrawLine({0, -10}, {0, 30});
    Click(QStringLiteral("sketch.centerline"));
    DrawRect(10, 0, 20, 15);
    ASSERT_EQ(Drawn().curves.size(), 5u);
    EXPECT_TRUE(Drawn().curves[0].centerline);
    EXPECT_TRUE(Drawn().curves[0].construction);
    EXPECT_FALSE(Drawn().curves[1].construction);
    EXPECT_TRUE(spark3d::document::IsClosedProfile(Drawn()));

    Click(QStringLiteral("sketch.driven"));
    EXPECT_TRUE(workspace.findChild<QToolButton*>(QStringLiteral("sketch.driven"))->isChecked());
    Click(QStringLiteral("sketch.dimension"));
    ClickCurve(1);
    ClickAt(15, -8);
    ASSERT_TRUE(Drawn().constraints.back().driven) << status;
    const int size = Drawn().constraints.back().id;
    Click(QStringLiteral("sketch.driven"));
    EXPECT_EQ(Canvas()->Editor().ToggleDriven({size}), "");
    EXPECT_FALSE(Drawn().constraints.back().driven);
}

TEST_F(DesktopSketchTest, ConstraintsCanBeHiddenAndOpenEndsMarked) {
    StartOn("XY Plane");
    DrawRect(0, 0, 30, 15);
    const auto signs = [this]() {
        QImage page(Canvas()->size(), QImage::Format_ARGB32);
        page.fill(Qt::white);
        QPainter painter(&page);
        Canvas()->PaintCopy(painter, page.size());
        painter.end();
        return page;
    };
    const auto shown = signs();
    Click(QStringLiteral("sketch.hide_constraints"));
    EXPECT_FALSE(Canvas()->ConstraintsShown());
    const auto hidden = signs();
    EXPECT_NE(shown, hidden);
    Click(QStringLiteral("sketch.show_constraints"));
    EXPECT_EQ(signs(), shown);

    Click(QStringLiteral("sketch.open_ends"));
    EXPECT_EQ(status, "The sketch has no open ends.");
    EXPECT_EQ(signs(), shown);
    DrawLine({40, 0}, {60, 10});
    EXPECT_EQ(Canvas()->Editor().OpenEnds().size(), 2u);
    EXPECT_TRUE(workspace.findChild<QToolButton*>(QStringLiteral("sketch.open_ends"))->isChecked());
    Click(QStringLiteral("sketch.open_ends"));
    EXPECT_FALSE(Canvas()->OpenEndsShown());
}

TEST_F(DesktopSketchTest, KeepRelationsStaysOnForTheNextSketch) {
    StartOn("XY Plane");
    EXPECT_FALSE(Canvas()->RelationsKept());
    Click(QStringLiteral("sketch.keep_relations"));
    EXPECT_TRUE(Canvas()->RelationsKept());
    EXPECT_TRUE(workspace.findChild<QToolButton*>(QStringLiteral("sketch.keep_relations"))->isChecked());
    DrawRect(0, 0, 30, 15);
    Click(QStringLiteral("sketch.finish"));
    StartOn("XY Plane");
    EXPECT_TRUE(Canvas()->RelationsKept());
    Click(QStringLiteral("sketch.keep_relations"));
    EXPECT_FALSE(Canvas()->RelationsKept());
}

TEST_F(DesktopSketchTest, SizesAreTypedWhileDrawing) {
    StartOn("XY Plane");
    Click(QStringLiteral("sketch.rect"));
    ClickAt(0, 0);
    HoverAt(20, 10);
    Type("60");
    EXPECT_NE(Canvas()->ShownSizes().join(' ').indexOf("60"), -1);
    QTest::keyClick(Canvas(), Qt::Key_Tab);
    Type("40");
    QTest::keyClick(Canvas(), Qt::Key_Return);
    ASSERT_EQ(Drawn().curves.size(), 4u) << status;
    double right = 0;
    double top = 0;
    for (const auto& point : Drawn().points) {
        right = std::max(right, point.at.u);
        top = std::max(top, point.at.v);
    }
    EXPECT_NEAR(right, 60.0, 1.0e-6);
    EXPECT_NEAR(top, 40.0, 1.0e-6);
    // The corner is held by the origin and both sizes are dimensions, so nothing can move.
    EXPECT_EQ(Canvas()->Editor().Status().dof, 0);

    // A line can start at a typed place. Letters go on with a formula, but start tools otherwise.
    Click(QStringLiteral("sketch.circle"));
    ClickAt(-30, 20);
    HoverAt(-25, 20);
    Type("2*(4+6)");
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Circle);
    QTest::keyClick(Canvas(), Qt::Key_Return);
    ASSERT_EQ(Drawn().curves.size(), 5u) << status;
    EXPECT_NEAR(Drawn().curves.back().radius, 10.0, 1.0e-6);
}

TEST_F(DesktopSketchTest, TheOtherSizeIsChosenWithTheMouse) {
    StartOn("XY Plane");
    Click(QStringLiteral("sketch.rect"));
    ClickAt(0, 0);
    HoverAt(20, 10);
    const QPoint pointer = Canvas()->ToScreen({20, 10}).toPoint();
    Type("60");
    const int row = QFontMetrics(Canvas()->font()).height() + 6;
    const QPoint second = pointer + QPoint(18 + 8, 18 + row + row / 2);
    QTest::mouseMove(Canvas(), second); // The sizes wait for the pointer.
    QTest::mouseClick(Canvas(), Qt::LeftButton, {}, second);
    EXPECT_TRUE(Drawn().curves.empty()) << "the click chose a size and did not end the rectangle";
    Type("40");
    QTest::keyClick(Canvas(), Qt::Key_Return);
    ASSERT_EQ(Drawn().curves.size(), 4u) << status;
    double top = 0;
    double right = 0;
    for (const auto& point : Drawn().points) {
        top = std::max(top, std::abs(point.at.v));
        right = std::max(right, std::abs(point.at.u));
    }
    EXPECT_NEAR(right, 60.0, 1.0e-6);
    EXPECT_NEAR(top, 40.0, 1.0e-6);
}

TEST_F(DesktopSketchTest, SizesAreTypedInTheUnitOfTheDocument) {
    ClickAndAccept(QStringLiteral("unitsButton"), {{"unit", 1}});
    StartOn("XY Plane");
    const auto circle = [&](const char* typed) {
        Click(QStringLiteral("sketch.circle"));
        ClickAt(-30, 20);
        HoverAt(-20, 20);
        EXPECT_TRUE(Canvas()->ShownSizes().join(' ').endsWith("in")) << Canvas()->ShownSizes().join(' ').toStdString();
        Type(typed);
        QTest::keyClick(Canvas(), Qt::Key_Return);
        EXPECT_TRUE(Error().empty()) << Error();
        const double radius = Drawn().curves.empty() ? 0.0 : Drawn().curves.back().radius;
        Canvas()->CancelTool();
        return 2.0 * radius;
    };
    EXPECT_NEAR(circle("1"), 25.4, 1.0e-6);
    EXPECT_NEAR(circle("1 1/2"), 38.1, 1.0e-6);
    EXPECT_NEAR(circle("12 mm"), 12.0, 1.0e-6);
    EXPECT_NEAR(circle("2*(1+0.5)"), 76.2, 1.0e-6);

    // The box on a dimension shows and takes inches too.
    const auto dimension = Drawn().constraints.back();
    ASSERT_TRUE(spark3d::document::IsDimension(dimension.kind));
    Canvas()->EditSize(dimension.id);
    auto* box = Canvas()->findChild<QLineEdit*>(QStringLiteral("sketchSize"));
    ASSERT_NE(box, nullptr);
    EXPECT_EQ(box->text(), "3");
    QTest::keyClicks(box, QStringLiteral("2"));
    QTest::keyClick(box, Qt::Key_Return);
    EXPECT_NEAR(2.0 * Drawn().curves.back().radius, 50.8, 1.0e-6) << status;
}

TEST_F(DesktopSketchTest, EscapeEndsTheToolAndLeavesTheSketchOpen) {
    StartOn("XY Plane");
    Click(QStringLiteral("sketch.rect"));
    ClickAt(0, 0);
    for (int i = 0; i < 4; ++i) {
        QTest::keyClick(Canvas(), Qt::Key_Escape);
    }
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Select);
    EXPECT_TRUE(Canvas()->isVisibleTo(&workspace));
    EXPECT_TRUE(Drawn().curves.empty());
}

TEST_F(DesktopSketchTest, EveryKindOfRectangleCircleArcAndSlotIsDrawn) {
    StartOn("XY Plane");
    struct Case {
        const char* command;
        std::vector<Vec2> clicks;
        std::size_t curves; // Without construction lines
        bool isClosed;
    };
    const std::vector<Case> cases{
        {"sketch.rect", {{5, 5}, {25, 20}}, 4, true},
        {"sketch.rect_three_point", {{5, 5}, {25, 12}, {20, 25}}, 4, true},
        {"sketch.rect_center", {{10, 10}, {25, 20}}, 4, true},
        {"sketch.rect_center_three_point", {{10, 10}, {25, 16}, {8, 20}}, 4, true},
        {"sketch.circle", {{10, 10}, {20, 10}}, 1, true},
        {"sketch.circle_two_point", {{5, 10}, {25, 12}}, 1, true},
        {"sketch.circle_three_point", {{5, 5}, {25, 8}, {12, 22}}, 1, true},
        {"sketch.ellipse", {{10, 10}, {28, 14}, {8, 18}}, 1, true},
        {"sketch.arc", {{10, 10}, {25, 10}, {10, 24}}, 1, false},
        {"sketch.arc3", {{5, 5}, {25, 8}, {14, 16}}, 1, false},
        {"sketch.slot", {{5, 10}, {25, 14}, {14, 18}}, 4, true},
        {"sketch.slot_overall", {{5, 10}, {30, 14}, {16, 18}}, 4, true},
        {"sketch.slot_center", {{10, 10}, {25, 14}, {12, 16}}, 4, true},
        {"sketch.slot_arc_three_point", {{-20, 5}, {20, 5}, {0, 20}, {0, 25}}, 4, true},
        {"sketch.slot_arc_center", {{3, -20}, {25, 8}, {-22, 8}, {3, 22}}, 4, true},
    };
    for (const auto& [command, clicks, curves, isClosed] : cases) {
        Click(QString::fromLatin1(command));
        for (const auto& at : clicks) {
            HoverAt(at.u, at.v);
            ClickAt(at.u, at.v);
        }
        const auto drawn = std::count_if(Drawn().curves.begin(), Drawn().curves.end(), [](const auto& c) { return !c.construction; });
        EXPECT_EQ(static_cast<std::size_t>(drawn), curves) << command << ": " << status;
        EXPECT_EQ(spark3d::document::IsClosedProfile(Drawn()), isClosed) << command;
        Run("edit.undo");
        EXPECT_TRUE(Drawn().curves.empty()) << command;
    }
    // The button of the group keeps the kind that was used last.
    EXPECT_NE(workspace.findChild<QToolButton*>(QStringLiteral("sketch.slot_arc_center")), nullptr);
    EXPECT_EQ(workspace.findChild<QToolButton*>(QStringLiteral("sketch.rect")), nullptr);
    Click(QStringLiteral("sketch.rect"));
    EXPECT_TRUE(workspace.findChild<QToolButton*>(QStringLiteral("sketch.rect"))->isChecked());
}

TEST_F(DesktopSketchTest, TangentShapesTouchWhatWasClicked) {
    StartOn("XY Plane");
    DrawLine({-30, -10}, {30, -10});
    DrawLine({-28, -8}, {-2, 30});
    DrawLine({28, -8}, {2, 30});
    Click(QStringLiteral("sketch.circle_tangent"));
    for (int i = 0; i < 3; ++i) {
        ClickCurve(i);
    }
    ASSERT_EQ(Drawn().curves.size(), 4u) << status;
    const auto center = spark3d::document::GeometryOf(Drawn(), Drawn().curves.back()).points[0];
    EXPECT_NEAR(center.v - Ends(0)[0].v, Drawn().curves.back().radius, 1.0e-6);

    Click(QStringLiteral("sketch.arc_tangent"));
    ClickAt(0, 20);
    EXPECT_NE(status.find("Click the end"), std::string::npos) << status;
    ClickAt(30, -10);
    ClickAt(40, 0);
    ASSERT_EQ(Drawn().curves.size(), 5u) << status;
    EXPECT_EQ(Drawn().curves.back().kind, spark3d::kernel::SketchCurveKind::Arc);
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
    StartOn("XY Plane");
    Run("tools.measure");
    EXPECT_NE(status.find("Finish the sketch"), std::string::npos) << status;
    EXPECT_FALSE(workspace.findChild<QAction*>(QStringLiteral("model.delete_heal"))->isEnabled());

    // Esc stops the tool.
    workspace.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&workspace));
    QTest::keyClick(Canvas(), Qt::Key_L);
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Line);
    QTest::keyClick(Canvas(), Qt::Key_Escape);
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Select);
    EXPECT_TRUE(Canvas()->isVisible());
    Click(QStringLiteral("sketch.finish"));
    EXPECT_FALSE(Canvas()->isVisible());
    EXPECT_EQ(session.ListFeatures().size(), 1u); // An empty sketch adds nothing.
    EXPECT_TRUE(workspace.findChild<QToolButton*>(QStringLiteral("boxButton"))->isEnabled());
    EXPECT_FALSE(workspace.findChild<QToolButton*>(QStringLiteral("sketch.line"))->isEnabled());
    Run("sketch.line");
    EXPECT_NE(status.find("Start a sketch"), std::string::npos) << status;
}

TEST_F(DesktopSketchTest, ACommandOfTheModelFinishesTheSketchAndUsesIt) {
    const auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    const auto sketchTabs = [&]() {
        int count = 0;
        for (int i = 0; i < ribbon->count(); ++i) {
            count += ribbon->isTabVisible(i) && ribbon->tabText(i) == QStringLiteral("Sketch") ? 1 : 0;
        }
        return count;
    };
    EXPECT_EQ(sketchTabs(), 0);
    StartOn("XY Plane");
    EXPECT_EQ(sketchTabs(), 1);
    DrawRect(0, 0, 40, 20);
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 5}});
    EXPECT_FALSE(Canvas()->isVisible());
    EXPECT_EQ(sketchTabs(), 0);
    ASSERT_EQ(session.ListBodies().size(), 1u) << status;
    EXPECT_NEAR(session.ListBodies()[0].volume, 4000.0, 50.0); // Drawn to the nearest pixel
}

TEST_F(DesktopSketchTest, AnOpenSketchIsSavedOrAskedAbout) {
    StartOn("XY Plane");
    EXPECT_FALSE(workspace.IsModified());
    DrawRect(-10, -10, 10, 10);
    EXPECT_TRUE(workspace.IsModified());
    EXPECT_EQ(title.back(), '*');

    Answer(QMessageBox::Cancel);
    Run("file.close");
    EXPECT_TRUE(Canvas()->isVisible());
    ASSERT_EQ(Drawn().curves.size(), 4u);

    const QString path = folder.filePath(QStringLiteral("sketch.SPARK"));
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
    StartOn("XY Plane");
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
    StartOn("XY Plane");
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
    StartOn("XY Plane");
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
    StartOn("XY Plane");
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

TEST_F(DesktopSketchTest, FormulasOfDimensionsAreInInches) {
    session.SetSketchSolver(spark3d::sketch::SolveConstraints);
    ASSERT_TRUE(session.SetGlobalParameter("width", "10").ok);
    ASSERT_TRUE(spark3d::document::SetUnit(session, spark3d::document::LengthUnit::Inch).ok);
    StartOn("XY Plane");
    DrawRect(-20, -10, 20, 10);
    ClickAt(0, -10);
    ClickAndUse(QStringLiteral("sketch.dimension"), [&](QDialog& panel) {
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("value"))->findChild<QLineEdit*>()->setText(QStringLiteral("width + 1"));
        Accept(panel);
    });
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_NEAR(Drawn().constraints.back().value, 35.4, 1.0e-6);
    const auto before = Drawn().constraints.back().formula;
    for (int i = 0; i < 2; ++i) {
        Canvas()->EditSize(Drawn().constraints.back().id);
        ASSERT_NE(SizeBox(), nullptr);
        EXPECT_EQ(SizeBox()->text(), QStringLiteral("width + 1 in"));
        QTest::keyClick(SizeBox(), Qt::Key_Return);
        EXPECT_EQ(Drawn().constraints.back().formula, i == 0 ? before : Drawn().constraints.back().formula);
        EXPECT_NEAR(Drawn().constraints.back().value, 35.4, 1.0e-6) << status;
    }
}

TEST_F(DesktopSketchTest, TheLineToolDragsArcs) {
    StartOn("XY Plane");
    ASSERT_NE(Canvas(), nullptr) << status;
    Click(QStringLiteral("sketch.line"));
    ClickAt(-20, 0);
    ClickAt(0, 0.1);
    const auto drag = [&](const Vec2& from, const Vec2& by, const Vec2& to) {
        const auto place = [&](const Vec2& at) { return Canvas()->ToScreen(at).toPoint(); };
        QTest::mousePress(Canvas(), Qt::LeftButton, {}, place(from));
        for (const auto& at : {by, to}) {
            QMouseEvent move(QEvent::MouseMove, place(at), Canvas()->mapToGlobal(place(at)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(Canvas(), &move);
        }
        QTest::mouseRelease(Canvas(), Qt::LeftButton, {}, place(to));
    };
    drag({0, 0}, {5, 0}, {10, 10}); // Along the line, so it goes on smoothly.
    ASSERT_EQ(Drawn().curves.back().kind, spark3d::kernel::SketchCurveKind::Arc) << status;
    const auto arc = Ends(static_cast<int>(Drawn().curves.size()) - 1);
    EXPECT_NEAR(arc[0].u, 0.0, 0.5);
    EXPECT_NEAR(arc[0].v, 10.0, 0.5);
    ClickAt(10, 25); // A line goes on from the end of the arc.
    EXPECT_EQ(Drawn().curves.back().kind, spark3d::kernel::SketchCurveKind::Line);
    EXPECT_EQ(Drawn().curves.back().points[0], Drawn().curves[Drawn().curves.size() - 2].points[2]);
    drag({10, 25}, {5, 25}, {0, 35}); // Across the line, so it leaves at a right angle.
    ASSERT_EQ(Drawn().curves.back().kind, spark3d::kernel::SketchCurveKind::Arc) << status;
    const auto square = Ends(static_cast<int>(Drawn().curves.size()) - 1);
    EXPECT_NEAR(square[0].u, 10.0, 0.5);
    EXPECT_NEAR(square[0].v, 35.0, 0.5);
}

TEST_F(DesktopSketchTest, ControlPointSplineIsDrawnByClicks) {
    StartOn("XY Plane");
    Click(QStringLiteral("sketch.spline_control"));
    ClickAt(-20, 0);
    ClickAt(-10, 20);
    ClickAt(10, 20);
    ClickAt(20, 0);
    QTest::keyClick(Canvas(), Qt::Key_Return);
    ASSERT_EQ(Drawn().curves.size(), 1u) << status;
    EXPECT_EQ(Drawn().curves[0].kind, spark3d::kernel::SketchCurveKind::ControlSpline);
    EXPECT_EQ(Drawn().curves[0].points.size(), 4u);
}

TEST_F(DesktopSketchTest, EquationCurvesFollowParameters) {
    session.SetSketchSolver(spark3d::sketch::SolveConstraints);
    ASSERT_TRUE(session.SetGlobalParameter("size", "10").ok);
    StartOn("XY Plane");
    const auto type = [this](const char* first, const char* second, const char* to) {
        return [=, this](QDialog& panel) {
            panel.findChild<QLineEdit*>(QStringLiteral("first"))->setText(QString::fromLatin1(first));
            panel.findChild<QLineEdit*>(QStringLiteral("second"))->setText(QString::fromLatin1(second));
            panel.findChild<QLineEdit*>(QStringLiteral("to"))->setText(QString::fromLatin1(to));
            Accept(panel);
        };
    };
    ClickAndUse(QStringLiteral("sketch.equation"), type("2 * size * cos(t)", "size * sin(t)", "2 * pi"));
    ASSERT_EQ(Drawn().curves.size(), 1u) << status << Error();
    // Double-click it to change the formulas.
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        type("size * cos(t)", "size * sin(t)", "2 * pi")(*panel);
    });
    QTest::mouseDClick(Canvas(), Qt::LeftButton, {}, Canvas()->ToScreen({0, 10}).toPoint());
    QCoreApplication::processEvents();
    EXPECT_EQ(Drawn().curves[0].equation.first, "size * cos(t)");
    Click(QStringLiteral("sketch.finish"));
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 5}});
    EXPECT_NEAR(Volume(LastBody()), 500.0 * std::numbers::pi, 1.0);
    EXPECT_FALSE(session.RemoveGlobalParameter("size").ok);
    ASSERT_TRUE(session.RenameGlobalParameter("size", "radius").ok);
    const auto wider = session.SetGlobalParameter("radius", "20");
    ASSERT_TRUE(wider.ok) << wider.error;
    EXPECT_NEAR(Volume(LastBody()), 2000.0 * std::numbers::pi, 4.0);

    const auto saved = spark3d::document::SerializeSketch(*session.ListFeatures()[0].sketch);
    const auto read = spark3d::document::ParseSketch(saved);
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.value.curves[0].equation.first, "radius * cos(t)");
}

TEST_F(DesktopSketchTest, DrawingFilesBecomeCurvesOfTheSketch) {
    QTemporaryDir files;
    const QString file = files.filePath(QStringLiteral("plate.dxf"));
    {
        QFile out(file);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write("0\nSECTION\n2\nHEADER\n9\n$INSUNITS\n70\n1\n0\nENDSEC\n0\nSECTION\n2\nENTITIES\n"
                  "0\nLWPOLYLINE\n8\nOUTLINE\n90\n4\n70\n1\n10\n5\n20\n5\n10\n7\n20\n5\n10\n7\n20\n6\n10\n5\n20\n6\n"
                  "0\nLINE\n8\nNOTES\n10\n0\n20\n0\n11\n50\n21\n50\n"
                  "0\nTEXT\n8\nNOTES\n10\n0\n20\n0\n40\n1\n1\nPlate\n0\nENDSEC\n0\nEOF\n");
    }
    EXPECT_FALSE(workspace.InsertDrawing(file)); // No sketch is open.
    StartOn("XY Plane");
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        auto* layers = panel->findChild<QListWidget*>(QStringLiteral("layers"));
        ASSERT_NE(layers, nullptr);
        ASSERT_EQ(layers->count(), 2);
        layers->item(0)->setCheckState(Qt::Unchecked);
        EXPECT_EQ(layers->item(0)->text().toStdString(), "NOTES");
        Accept(*panel);
    });
    ASSERT_TRUE(workspace.InsertDrawing(file)) << Error();
    EXPECT_NE(Error().find("TEXT"), std::string::npos) << Error();
    ASSERT_EQ(Drawn().curves.size(), 4u);
    Click(QStringLiteral("sketch.finish"));
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 10}});
    EXPECT_NEAR(Volume(LastBody()), 2.0 * 25.4 * 25.4 * 10.0, 0.1); // The file is in inches.
    EXPECT_NEAR(session.ListBodies().front().bounds.min.x, 0.0, 1.0e-3);
}

TEST_F(DesktopSketchTest, LayersOfTheSheetAreNotInsertedUnasked) {
    QTemporaryDir files;
    const QString file = files.filePath(QStringLiteral("print.dxf"));
    {
        QFile out(file);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write("0\nSECTION\n2\nENTITIES\n");
        for (const char* layer : {"OUTLINE", "BORDER", "DIM", "CENTER"}) {
            out.write(QByteArray("0\nLINE\n8\n") + layer + "\n10\n0\n20\n0\n11\n50\n21\n50\n");
        }
        out.write("0\nENDSEC\n0\nEOF\n");
    }
    StartOn("XY Plane");
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        auto* layers = panel->findChild<QListWidget*>(QStringLiteral("layers"));
        ASSERT_NE(layers, nullptr);
        for (int i = 0; i < layers->count(); ++i) {
            EXPECT_EQ(layers->item(i)->checkState() == Qt::Checked, layers->item(i)->text() == QStringLiteral("OUTLINE")) << layers->item(i)->text().toStdString();
        }
        EXPECT_NE(panel->findChild<QLabel*>(QStringLiteral("leftOut")), nullptr);
        Accept(*panel);
    });
    ASSERT_TRUE(workspace.InsertDrawing(file)) << Error();
    EXPECT_EQ(Drawn().curves.size(), 1U);
}

TEST_F(DesktopSketchTest, LinesOfAPdfPageBecomeCurvesOfTheSketch) {
    QTemporaryDir files;
    const QString file = files.filePath(QStringLiteral("two.pdf"));
    {
        QFile out(file);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write("%PDF-1.4\n1 0 obj <</Type/Catalog/Pages 2 0 R>> endobj\n2 0 obj <</Type/Pages/Count 2/Kids[3 0 R 4 0 R]>> endobj\n"
                  "3 0 obj <</Type/Page/Parent 2 0 R>> endobj\n4 0 obj <</Type/Page/Parent 2 0 R/Contents 5 0 R>> endobj\n"
                  "5 0 obj <</Length 20>> stream\n72 72 144 72 re S   \nendstream endobj\ntrailer <</Root 1 0 R>>\n%%EOF\n");
    }
    StartOn("XY Plane");
    QTimer::singleShot(0, [&]() {
        auto* which = OpenDialog();
        ASSERT_NE(which, nullptr);
        auto* page = which->findChild<QDoubleSpinBox*>(QStringLiteral("page"));
        ASSERT_NE(page, nullptr);
        EXPECT_EQ(page->maximum(), 2.0);
        page->setValue(2.0);
        QTimer::singleShot(0, [&]() {
            auto* panel = OpenDialog();
            ASSERT_NE(panel, nullptr);
            Accept(*panel);
        });
        Accept(*which);
    });
    ASSERT_TRUE(workspace.InsertDrawing(file)) << Error();
    ASSERT_EQ(Drawn().curves.size(), 4u);
    Click(QStringLiteral("sketch.finish"));
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 10}});
    EXPECT_NEAR(Volume(LastBody()), 2.0 * 25.4 * 25.4 * 10.0, 0.1); // 72 points are an inch.
}

TEST_F(DesktopSketchTest, PointsOfASheetAreInsertedDimensionedAndStretched) {
    QTemporaryDir files;
    const QString file = files.filePath(QStringLiteral("points.csv"));
    {
        QFile out(file);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write("cm,\nX,Y\n0,0\n4,0\n4,2\n0,2\n0,0\n");
    }
    StartOn("XY Plane");
    const auto accept = [this](const std::function<void(QDialog&)>& fill) {
        QTimer::singleShot(0, [this, fill]() {
            auto* panel = OpenDialog();
            ASSERT_NE(panel, nullptr);
            fill(*panel);
            Accept(*panel);
        });
    };
    accept([](QDialog& panel) { panel.findChild<QComboBox*>(QStringLiteral("join"))->setCurrentIndex(1); });
    ASSERT_TRUE(workspace.InsertPoints(file)) << Error();
    ASSERT_EQ(Drawn().curves.size(), 4u);
    EXPECT_TRUE(spark3d::document::IsClosedProfile(Drawn()));
    accept([](QDialog&) {});
    workspace.ExecuteRegistryCommand(QStringLiteral("sketch.auto_dimension"));
    EXPECT_NE(status.find("fully constrained"), std::string::npos) << status;
    ClickCurve(1);
    accept([](QDialog&) {}); // 10 mm to the right
    Click(QStringLiteral("sketch.stretch"));
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_NEAR(Ends(0)[1].u, 50.0, 1.0e-6);
}

TEST_F(DesktopSketchTest, PicturesToTraceStandOnALineAndAreSaved) {
    QTemporaryDir files;
    const QString file = files.filePath(QStringLiteral("photo.png"));
    QImage red(80, 40, QImage::Format_RGB32);
    red.fill(Qt::red);
    red.setText(QStringLiteral("Author"), QStringLiteral("Somebody"));
    ASSERT_TRUE(red.save(file));
    StartOn("XY Plane");
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        Accept(*panel);
    });
    ASSERT_TRUE(workspace.InsertPicture(file)) << Error();
    ASSERT_EQ(Drawn().images.size(), 1u);
    EXPECT_DOUBLE_EQ(Drawn().images[0].aspect, 0.5);
    EXPECT_EQ(Drawn().images[0].data->find("Somebody"), std::string::npos);
    ASSERT_EQ(Drawn().curves.size(), 1u);
    EXPECT_TRUE(Drawn().curves[0].construction);

    const auto colorAt = [&](double u, double v) {
        QImage page(Canvas()->size(), QImage::Format_ARGB32);
        page.fill(Qt::white);
        QPainter painter(&page);
        Canvas()->PaintCopy(painter, page.size());
        painter.end();
        return page.pixelColor(Canvas()->ToScreen({u, v}).toPoint());
    };
    EXPECT_GT(colorAt(50, 25).red(), colorAt(50, 25).green() + 100);
    EXPECT_LT(colorAt(50, -3).red(), colorAt(50, -3).green() + 50); // Below the picture

    const auto saved = spark3d::document::SerializeSketch(Drawn());
    const auto read = spark3d::document::ParseSketch(saved);
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.value.images.size(), 1u);
    EXPECT_EQ(*read.value.images[0].data, *Drawn().images[0].data);

    // Double-click the lower edge to change how strongly the picture shows.
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        Accept(*panel);
    });
    QTest::mouseDClick(Canvas(), Qt::LeftButton, {}, Canvas()->ToScreen({30, 0}).toPoint());
    QCoreApplication::processEvents();
    EXPECT_EQ(status, "Changed the picture.");

    ClickCurve(0);
    workspace.ExecuteRegistryCommand(QStringLiteral("sketch.delete"));
    EXPECT_TRUE(Drawn().images.empty()); // It goes with its line.
    Canvas()->Editor().Undo();
    EXPECT_EQ(Drawn().images.size(), 1u);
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

TEST_F(DesktopSketchTest, ClosingTheSketchReturnsToTheTabItWasStartedFrom) {
    auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    const auto tab = [&]() { return ribbon->tabText(ribbon->currentIndex()); };
    const auto open = [&](const char* name) {
        for (int i = 0; i < ribbon->count(); ++i) {
            if (ribbon->tabText(i) == QLatin1String(name)) {
                ribbon->setCurrentIndex(i);
            }
        }
        ASSERT_EQ(tab(), QLatin1String(name));
    };

    open("Sheet Metal");
    Click(QStringLiteral("sheetSketchButton"));
    ClickRow("XY Plane");
    ASSERT_TRUE(Canvas()->isVisible());
    EXPECT_EQ(tab(), "Sketch");
    DrawRect(0, 0, 40, 20);
    Click(QStringLiteral("sketch.finish"));
    EXPECT_FALSE(Canvas()->isVisible());
    EXPECT_EQ(tab(), "Sheet Metal");

    Click(QStringLiteral("sheetSketchButton"));
    ClickRow("XY Plane");
    open("View"); // Looking at the View tab on the way changes nothing.
    Click(QStringLiteral("sketch.cancel"));
    EXPECT_EQ(tab(), "Sheet Metal");

    open("3D Model");
    StartOn("XY Plane");
    Click(QStringLiteral("sketch.finish"));
    EXPECT_EQ(tab(), "3D Model");
}

} // namespace
/// Sketches over a 3D view. The view stays hidden, because it needs OpenGL to draw itself.
class SketchViewTest : public DesktopSketchTest {
protected:
    SketchViewTest() {
        box = AddBox(100, 60, 40);
        view = new spark3d::viewport::ViewportWidget;
        workspace.AttachViewport(view);
        view->hide();
        view->renderWindow()->SetSize(1000, 600); // Otherwise it has a size only once it is drawn.
        view->SyncDocument(session);
        view->FitAll();
        before = Side();
    }

    Vec3 Side() const { return spark3d::viewport::DirectionToCamera(view->CaptureCameraState()); }

    void ExpectSide(const Vec3& side) {
        view->FinishTurn();
        EXPECT_NEAR(Side().x, side.x, 1.0e-6);
        EXPECT_NEAR(Side().y, side.y, 1.0e-6);
        EXPECT_NEAR(Side().z, side.z, 1.0e-6);
    }

    void SketchOnFace(const Vec3& normal) {
        Select(Face(box, normal));
        Click(QStringLiteral("startSketchButton"));
        ASSERT_NE(Canvas(), nullptr) << status;
        ASSERT_TRUE(Canvas()->isVisible()) << status;
    }

    void LookFrom(const Vec3& side) {
        view->TurnTo(spark3d::viewport::FacingCamera(view->CaptureCameraState(), {50, 30, 20}, side, up), false);
    }

    std::string box;
    spark3d::viewport::ViewportWidget* view = nullptr; // Owned by the workspace
    Vec3 before;
};

TEST_F(SketchViewTest, SliceLeavesOutWhatIsInFrontOfTheSketch) {
    StartOn("XZ Plane");
    view->FinishTurn();
    Click(QStringLiteral("sketch.slice"));
    ASSERT_TRUE(view->Section()) << status;
    const auto& normal = view->Section()->normal;
    EXPECT_NEAR(normal.x * Side().x + normal.y * Side().y + normal.z * Side().z, 1.0, 1.0e-6);
    Click(QStringLiteral("sketch.slice"));
    EXPECT_FALSE(view->Section());
    Click(QStringLiteral("sketch.slice"));
    Click(QStringLiteral("sketch.cancel"));
    EXPECT_FALSE(view->Section()); // The whole model is back after the sketch.
}

TEST_F(SketchViewTest, StartingASketchTurnsTheViewToItsPlane) {
    for (const Vec3 side : {Vec3{0, -1, 0}, Vec3{1, 0, 0}, Vec3{0, 0, 1}, Vec3{0, 0, -1}}) {
        SketchOnFace(side);
        ExpectSide(side);
        EXPECT_TRUE(Canvas()->FacesSketch());
        // Upright, and the whole part is in sight
        EXPECT_NEAR(Canvas()->ToScreen({0, 0}).x(), Canvas()->ToScreen({0, 10}).x(), 1.0e-6);
        EXPECT_GT(Canvas()->ToScreen({0, 0}).y(), Canvas()->ToScreen({0, 10}).y());
        for (int i = 0; i < 8; ++i) {
            const Vec3 corner{i & 1 ? 100.0 : 0.0, i & 2 ? 60.0 : 0.0, i & 4 ? 40.0 : 0.0};
            const auto at = spark3d::viewport::ProjectToScreen(view->CaptureCameraState(), Canvas()->width(),
                                                               Canvas()->height(), corner);
            ASSERT_TRUE(at);
            EXPECT_TRUE(Canvas()->rect().contains(QPointF(at->x, at->y).toPoint()));
        }
        Click(QStringLiteral("sketch.cancel"));
        ExpectSide(before);
    }
}

TEST_F(SketchViewTest, TheXZPlaneOpensFromTheFrontAndUpright) {
    StartOn("XZ Plane");
    ASSERT_NE(Canvas(), nullptr) << status;
    ExpectSide({0, -1, 0});
    EXPECT_TRUE(Canvas()->FacesSketch());
    const auto at = [this](const Vec3& place) {
        return *spark3d::viewport::ProjectToScreen(view->CaptureCameraState(), Canvas()->width(), Canvas()->height(), place);
    };
    EXPECT_LT(at({0, 0, 40}).y, at({0, 0, 0}).y);
    EXPECT_GT(at({100, 0, 0}).x, at({0, 0, 0}).x);
    // What is stored stays as it was in all versions: the plane, and which way its axes point.
    Click(QStringLiteral("sketch.point"));
    const auto up40 = at({30, 0, 20});
    QTest::mouseClick(Canvas(), Qt::LeftButton, {}, QPointF(up40.x, up40.y).toPoint());
    ASSERT_EQ(Drawn().points.size(), 1u);
    EXPECT_NEAR(Drawn().points[0].at.u, -30.0, 0.5);
    EXPECT_NEAR(Drawn().points[0].at.v, 20.0, 0.5);
    // Typed sizes count the way they are seen: 15 to the right, 5 up, then a line of 10 at 0 degrees.
    Click(QStringLiteral("sketch.line"));
    QTest::keyClicks(Canvas(), QStringLiteral("15"));
    QTest::keyClick(Canvas(), Qt::Key_Tab);
    QTest::keyClicks(Canvas(), QStringLiteral("5"));
    QTest::keyClick(Canvas(), Qt::Key_Return);
    QTest::keyClicks(Canvas(), QStringLiteral("10"));
    QTest::keyClick(Canvas(), Qt::Key_Tab);
    QTest::keyClicks(Canvas(), QStringLiteral("0"));
    QTest::keyClick(Canvas(), Qt::Key_Return);
    ASSERT_EQ(Drawn().points.size(), 3u) << status;
    EXPECT_NEAR(Drawn().points[1].at.u, -15.0, 1.0e-6);
    EXPECT_NEAR(Drawn().points[1].at.v, 5.0, 1.0e-6);
    EXPECT_NEAR(Drawn().points[2].at.u, -25.0, 1.0e-6);
    EXPECT_NEAR(Drawn().points[2].at.v, 5.0, 1.0e-6);
    Click(QStringLiteral("sketch.finish"));
    EXPECT_NEAR(session.ListFeatures().back().plane.normal.y, 1.0, 1.0e-9);
}

TEST_F(SketchViewTest, APlaneAlongXZOpensFromTheFrontToo) {
    FeatureNode plane;
    plane.type = FeatureType::WorkPlane;
    plane.name = "Front of the frame";
    plane.parameters = {{spark3d::document::param::kPlane, static_cast<double>(spark3d::document::StandardPlane::XZ)}, {spark3d::document::param::kOffset, -250.0}};
    ASSERT_TRUE(session.AddFeature(plane).ok);
    workspace.RefreshFromDocument();
    StartOn("Front of the frame");
    ASSERT_NE(Canvas(), nullptr) << status;
    ExpectSide({0, -1, 0});
}

TEST_F(SketchViewTest, AnOpenSketchIsSeenWithoutPerspective) {
    LookFrom({0, 0, 1});
    ASSERT_FALSE(view->CaptureCameraState().parallelProjection);
    StartOn("XY Plane");
    view->FinishTurn();
    EXPECT_TRUE(view->CaptureCameraState().parallelProjection);
    view->OrbitBy(30.0, 10.0);
    EXPECT_FALSE(view->CaptureCameraState().parallelProjection) << "turned away, it is a view like any other";
    Run("view.look_at");
    Click(QStringLiteral("sketch.cancel"));
    view->FinishTurn();
    EXPECT_FALSE(view->CaptureCameraState().parallelProjection);
}

TEST_F(SketchViewTest, ChamferTakesAFaceAndAnEdgeTogether) {
    Select(Face(box, up));
    const auto item = [&](SelectionKind kind, const std::string& id, int index) {
        return spark3d::viewport::SelectionInfo{kind, box, id, index, id};
    };
    ClickAndUse(QStringLiteral("chamferButton"), [&](QDialog& panel) {
        const auto below = EdgeAt(box, {50, 0, 0});
        view->ToggleSelection(item(SelectionKind::Edge, below, session.ResolveEdgeIndex(box, below).value_or(-1)));
        const auto* edges = panel.findChild<QToolButton*>(QStringLiteral("edges"));
        ASSERT_NE(edges, nullptr);
        EXPECT_TRUE(edges->text().contains(QStringLiteral("1 face and 1 edge"))) << edges->text().toStdString();
        Accept(panel);
    });
    ASSERT_EQ(session.ListFeatures().size(), 2u) << Error();
    EXPECT_EQ(session.ListFeatures().back().targetFaceIds.size(), 1u);
    EXPECT_EQ(session.ListFeatures().back().targetEdgeIds.size(), 1u);
}

TEST_F(DesktopSketchTest, ACutTurnsAroundOnlyWhenItWouldMissTheBody) {
    const auto bar = AddBox(100, 20, 20, {0, -10, -10});
    StartOn("YZ Plane");
    ASSERT_NE(Canvas(), nullptr) << status;
    DrawRect(-3, -3, 3, 3);
    Click(QStringLiteral("sketch.finish"));
    ClickAndUse(QStringLiteral("extrudeButton"), [](QDialog& panel) {
        const auto* side = panel.findChild<QComboBox*>(QStringLiteral("side"));
        auto* result = panel.findChild<QComboBox*>(QStringLiteral("operation"));
        result->setCurrentIndex(2);
        EXPECT_EQ(side->currentIndex(), 0) << "the bar is there already";
        result->setCurrentIndex(1);
        EXPECT_EQ(side->currentIndex(), 0);
        panel.reject();
    });
    Select(Face(bar, {1, 0, 0}));
    Click(QStringLiteral("startSketchButton"));
    DrawRect(-3, -3, 3, 3);
    Click(QStringLiteral("sketch.finish"));
    ClickAndUse(QStringLiteral("extrudeButton"), [](QDialog& panel) {
        const auto* side = panel.findChild<QComboBox*>(QStringLiteral("side"));
        auto* result = panel.findChild<QComboBox*>(QStringLiteral("operation"));
        result->setCurrentIndex(2);
        EXPECT_EQ(side->currentIndex(), 1) << "into the face";
        result->setCurrentIndex(1);
        EXPECT_EQ(side->currentIndex(), 0) << "and back when adding";
        panel.reject();
    });
}

TEST_F(DesktopSketchTest, RevolveStartsWithAnAxisBesideTheProfile) {
    StartOn("XY Plane");
    ASSERT_NE(Canvas(), nullptr) << status;
    DrawRect(-10, 5, 10, 15);
    Click(QStringLiteral("sketch.finish"));
    ClickAndUse(QStringLiteral("revolveButton"), [](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("axis"))->currentData().toInt(), spark3d::document::kSketchAxisU);
        panel.reject();
    });
}

TEST_F(DesktopSketchTest, AToolFromAListIsNotMarkedAfterItEnds) {
    StartOn("XY Plane");
    ASSERT_NE(Canvas(), nullptr) << status;
    auto* button = workspace.findChild<QToolButton*>(QStringLiteral("sketch.rect"));
    ASSERT_NE(button, nullptr);
    button->setAttribute(Qt::WA_UnderMouse); // As it is when its list opens. The list takes the events after that.
    QTest::mousePress(button, Qt::LeftButton, {}, QPoint(10, 60));
    auto* list = button->findChild<QMenu*>();
    list->findChild<QAction*>(QStringLiteral("sketch.rect_center"))->trigger();
    list->close();
    EXPECT_TRUE(button->isChecked());
    EXPECT_FALSE(button->testAttribute(Qt::WA_UnderMouse));
    Run("sketch.line");
    EXPECT_FALSE(button->isChecked());
    EXPECT_FALSE(button->isDown());
}

TEST_F(DesktopSketchTest, ATinyFirstShapeIsEnlarged) {
    StartOn("XY Plane");
    ASSERT_NE(Canvas(), nullptr) << status;
    const auto width = [this]() { return Canvas()->ToScreen({8, 0}).x() - Canvas()->ToScreen({0, 0}).x(); };
    ASSERT_LT(width(), 120.0);
    DrawRect(0, 0, 8, 7);
    const double large = width();
    EXPECT_GT(large, 200.0);
    DrawRect(20, 0, 21, 1);
    EXPECT_NEAR(width(), large, 1.0e-6) << "only the first shape moves the view";
}

TEST_F(SketchViewTest, FinishingKeepsALargeSketchInSight) {
    StartOn("XY Plane");
    ASSERT_NE(Canvas(), nullptr) << status;
    view->FinishTurn();
    for (int i = 0; i < 8; ++i) {
        view->ZoomAt(500, 300, 0.7);
    }
    DrawRect(-300, -200, 500, 300);
    ASSERT_EQ(Drawn().points.size(), 4u) << status;
    Click(QStringLiteral("sketch.finish"));
    ExpectSide(before);
    for (const Vec3 corner : {Vec3{-300, -200, 0}, Vec3{500, 300, 0}, Vec3{-300, 300, 0}, Vec3{500, -200, 0}}) {
        const auto at = spark3d::viewport::ProjectToScreen(view->CaptureCameraState(), view->width(), view->height(), corner);
        ASSERT_TRUE(at);
        EXPECT_TRUE(view->rect().contains(QPointF(at->x, at->y).toPoint())) << at->x << ", " << at->y;
    }
}

TEST_F(SketchViewTest, StartingASketchOnAPlaneTurnsTheViewToo) {
    StartOn("XY Plane");
    ASSERT_NE(Canvas(), nullptr) << status;
    view->FinishTurn();
    EXPECT_TRUE(Canvas()->FacesSketch());
}

TEST_F(SketchViewTest, DrawingWorksInATurnedView) {
    SketchOnFace({0, -1, 0});
    view->FinishTurn();
    LookFrom({1, -1, 0.8});
    EXPECT_FALSE(Canvas()->FacesSketch());
    DrawRect(10, 8, 60, 30);
    ASSERT_EQ(Drawn().points.size(), 4u) << status;
    for (const auto& point : Drawn().points) {
        EXPECT_LT(std::min(std::abs(point.at.u - 10), std::abs(point.at.u - 60)), 0.5);
        EXPECT_LT(std::min(std::abs(point.at.v - 8), std::abs(point.at.v - 30)), 0.5);
    }
    // Whoever turned the view keeps it.
    const Vec3 turned = Side();
    Click(QStringLiteral("sketch.finish"));
    ExpectSide(turned);
}

TEST_F(SketchViewTest, PerspectiveWithOrthoFacesShowsTheSketchFlat) {
    workspace.findChild<QToolButton*>(QStringLiteral("perspectiveOrthoFacesButton"))->click();
    ASSERT_FALSE(view->CaptureCameraState().parallelProjection);
    SketchOnFace({0, -1, 0});
    ExpectSide({0, -1, 0});
    EXPECT_TRUE(view->CaptureCameraState().parallelProjection);
    DrawRect(10, 8, 60, 30);
    EXPECT_EQ(Drawn().points.size(), 4u) << status;
    LookFrom({1, -1, 0.8});
    EXPECT_FALSE(view->CaptureCameraState().parallelProjection);
    LookFrom({0, -1, 0});
    Click(QStringLiteral("sketch.finish"));
    ExpectSide(before);
    EXPECT_FALSE(view->CaptureCameraState().parallelProjection);
    workspace.findChild<QToolButton*>(QStringLiteral("perspectiveButton"))->click();
}

TEST_F(SketchViewTest, NothingIsDrawnWhenTheSketchIsSeenFromTheSide) {
    SketchOnFace({0, -1, 0});
    view->FinishTurn();
    view->TurnTo(spark3d::viewport::FacingCamera(view->CaptureCameraState(), {50, 0, 20}, {1, 0, 0}, up), false);
    const QPoint middle = Canvas()->rect().center();
    EXPECT_FALSE(Canvas()->ToSketch(middle));
    Click(QStringLiteral("sketch.point"));
    QTest::mouseClick(Canvas(), Qt::LeftButton, {}, middle);
    EXPECT_TRUE(Drawn().points.empty());
    Run("view.look_at");
    ExpectSide({0, -1, 0});
    ClickAt(20, 20);
    EXPECT_EQ(Drawn().points.size(), 1u);
}

TEST_F(SketchViewTest, MiddleButtonAndWheelMoveTheView) {
    SketchOnFace({0, -1, 0});
    view->FinishTurn();
    const auto drag = [this](Qt::KeyboardModifiers keys) {
        auto* canvas = Canvas();
        QTest::mousePress(canvas, Qt::MiddleButton, keys, QPoint(300, 300));
        const QPointF to(380, 340);
        QMouseEvent move(QEvent::MouseMove, to, canvas->mapToGlobal(to), Qt::NoButton, Qt::MiddleButton, keys);
        QApplication::sendEvent(canvas, &move);
        QTest::mouseRelease(canvas, Qt::MiddleButton, keys, to.toPoint());
    };
    const QPointF origin = Canvas()->ToScreen({0, 0});
    drag({});
    EXPECT_TRUE(Canvas()->FacesSketch());
    EXPECT_GT(std::abs(Canvas()->ToScreen({0, 0}).x() - origin.x()), 5.0);
    const auto tenMillimeters = [this]() { return Canvas()->ToScreen({10, 0}).x() - Canvas()->ToScreen({0, 0}).x(); };
    const double length = tenMillimeters();
    const QPointF at(300, 300);
    QWheelEvent wheel(at, Canvas()->mapToGlobal(at), {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(Canvas(), &wheel);
    EXPECT_GT(std::abs(tenMillimeters() - length), 0.5);
    drag(Qt::ShiftModifier);
    EXPECT_FALSE(Canvas()->FacesSketch());
    // Otherwise Shift stays held for the tests after this one, and lists select differently.
    QTest::keyRelease(Canvas(), Qt::Key_Shift);
    EXPECT_EQ(QGuiApplication::keyboardModifiers(), Qt::NoModifier);
}

// --- Snaps, highlights, colors and linked dimensions ---

namespace {

/// Whether something of this color is drawn around a place of the canvas.
bool Shows(SketchCanvas& canvas, const Vec2& at, const std::function<bool(const QColor&)>& wanted, int reach = 3) {
    const QImage picture = canvas.grab().toImage();
    const QPoint middle = (canvas.ToScreen(at) * picture.devicePixelRatio()).toPoint();
    for (int y = -reach; y <= reach; ++y) {
        for (int x = -reach; x <= reach; ++x) {
            const QPoint p = middle + QPoint(x, y);
            if (picture.rect().contains(p) && wanted(picture.pixelColor(p))) {
                return true;
            }
        }
    }
    return false;
}

bool IsBlue(const QColor& c) { return c.blue() > c.red() + 90; }
bool IsOrange(const QColor& c) { return c.red() > c.blue() + 60 && c.red() > 170; }

} // namespace

TEST_F(DesktopSketchTest, LinesChangeColorOnceNothingCanMove) {
    StartOn("XY Plane");
    DrawLine({-30, 10}, {-5, 10});
    DrawLine({5, -12}, {30, -12});
    HoverAt(20, 30);
    EXPECT_TRUE(Shows(*Canvas(), {-20, 10}, IsBlue));
    EXPECT_TRUE(Shows(*Canvas(), {15, -12}, IsBlue));
    spark3d::sketch::SketchSelection first;
    first.curves = {Drawn().curves[0].id};
    ASSERT_EQ(Canvas()->Editor().AutoDimension(first, {}), "");
    Canvas()->AfterEdit();
    EXPECT_FALSE(Shows(*Canvas(), {-20, 10}, IsBlue)) << "this one is held";
    EXPECT_TRUE(Shows(*Canvas(), {15, -12}, IsBlue)) << "this one is not";
    ASSERT_EQ(Canvas()->Editor().AutoDimension({}, {}), "");
    Canvas()->AfterEdit();
    EXPECT_FALSE(Shows(*Canvas(), {15, -12}, IsBlue));
    EXPECT_TRUE(Canvas()->Editor().IsFullyConstrained());
}

TEST_F(DesktopSketchTest, TheCurveUnderThePointerLightsUp) {
    StartOn("XY Plane");
    DrawLine({-30, 10}, {-5, 10});
    HoverAt(20, -20);
    EXPECT_FALSE(Shows(*Canvas(), {-22, 10}, IsOrange));
    HoverAt(-22, 10);
    EXPECT_TRUE(Shows(*Canvas(), {-26, 10}, IsOrange));
    HoverAt(20, -20);
    EXPECT_FALSE(Shows(*Canvas(), {-26, 10}, IsOrange));
}

TEST_F(DesktopSketchTest, SnapsAreSwitchedInTheirPanel) {
    StartOn("XY Plane");
    DrawLine({-30, 10}, {-6, 10});
    const Vec2 middle{0.5 * (Ends(0)[0].u + Ends(0)[1].u), Ends(0)[0].v};
    const auto drawFromMiddle = [&]() {
        Canvas()->SetTool(SketchCanvas::Tool::Line);
        const auto at = Canvas()->ToScreen(middle) + QPointF(3, 3);
        QTest::mouseClick(Canvas(), Qt::LeftButton, {}, at.toPoint());
        ClickAt(-10, 25);
        Canvas()->CancelTool();
        const auto from = Ends(static_cast<int>(Drawn().curves.size()) - 1)[0];
        Run("edit.undo");
        return std::hypot(from.u - middle.u, from.v - middle.v);
    };
    EXPECT_LT(drawFromMiddle(), 1.0e-6);
    ClickAndUse(QStringLiteral("sketch.snaps"), [&](QDialog& panel) {
        for (const auto* name : {"snap.on", "snap.ends", "snap.middles", "snap.centers", "snap.quadrants", "snap.crossings", "snap.curves", "snap.model"}) {
            auto* box = panel.findChild<QCheckBox*>(QString::fromLatin1(name));
            ASSERT_NE(box, nullptr) << name;
            EXPECT_TRUE(box->isChecked()) << name;
        }
        panel.findChild<QCheckBox*>(QStringLiteral("snap.on"))->setChecked(false);
        panel.accept();
    });
    EXPECT_FALSE(Canvas()->Snaps().on);
    EXPECT_GT(drawFromMiddle(), 1.0e-3);
    ClickAndUse(QStringLiteral("sketch.snaps"), [&](QDialog& panel) {
        panel.findChild<QCheckBox*>(QStringLiteral("snap.on"))->setChecked(true);
        panel.accept();
    });
    EXPECT_LT(drawFromMiddle(), 1.0e-6);
}

TEST_F(DesktopSketchTest, LinesSnapToCornersOfTheModel) {
    const auto box = AddBox(40, 40, 10);
    Select(Face(box, up));
    Click(QStringLiteral("startSketchButton"));
    ASSERT_NE(Canvas(), nullptr) << status;
    Canvas()->SetTool(SketchCanvas::Tool::Line);
    const auto corner = Canvas()->ToScreen({40, 40}) + QPointF(-3, 3);
    QTest::mouseClick(Canvas(), Qt::LeftButton, {}, corner.toPoint());
    ClickAt(20, 12);
    Canvas()->CancelTool();
    const auto& curves = Drawn().curves;
    const auto line = std::find_if(curves.begin(), curves.end(), [](const auto& curve) { return !curve.fixed; });
    ASSERT_NE(line, curves.end()) << status;
    const auto start = spark3d::document::GeometryOf(Drawn(), *line).points.front();
    EXPECT_NEAR(start.u, 40.0, 1.0e-6);
    EXPECT_NEAR(start.v, 40.0, 1.0e-6);
}

TEST_F(DesktopSketchTest, ADimensionTakesTheNameOfTheOneThatIsClicked) {
    StartOn("XY Plane");
    DrawLine({-30, 20}, {-5, 20});
    DrawLine({5, -15}, {20, -15});
    Click(QStringLiteral("sketch.dimension"));
    ClickCurve(0);
    PlaceSize(-18, 28, "24");
    ClickCurve(1);
    ClickAt(12, -25);
    ASSERT_TRUE(SizeBox()->isVisibleTo(&workspace)) << status;
    SizeBox()->selectAll();
    const auto constraints = Drawn().constraints; // A copy, because each edit replaces them
    const auto size = std::find_if(constraints.begin(), constraints.end(), [](const auto& c) { return std::abs(c.value - 24.0) < 1.0e-9; });
    ASSERT_NE(size, constraints.end());
    const auto name = spark3d::document::SizeName(*size);
    ClickAt(0.5 * (Ends(0)[0].u + Ends(0)[1].u) + size->place.u, Ends(0)[0].v + size->place.v);
    ASSERT_TRUE(SizeBox()->isVisibleTo(&workspace)) << "it stays open";
    EXPECT_EQ(SizeBox()->text().toStdString(), name);
    QTest::keyClicks(SizeBox(), QStringLiteral(" / 2"));
    QTest::keyClick(SizeBox(), Qt::Key_Return);
    EXPECT_NEAR(Ends(1)[1].u - Ends(1)[0].u, 12.0, 1.0e-6) << status;
    ASSERT_EQ(Canvas()->Editor().SetDimension(size->id, 30.0), "");
    EXPECT_NEAR(Ends(1)[1].u - Ends(1)[0].u, 15.0, 1.0e-6);
}

TEST_F(SketchViewTest, ProjectTakesAllEdgesOfAFaceAtOnce) {
    SketchOnFace(up);
    view->FinishTurn();
    Click(QStringLiteral("sketch.project"));
    ClickAt(50, 30); // Far from every edge
    ASSERT_EQ(Drawn().curves.size(), 4u) << status;
    for (const auto& curve : Drawn().curves) {
        EXPECT_TRUE(curve.fixed);
    }
    Run("edit.undo");
    EXPECT_TRUE(Drawn().curves.empty()) << "they are one step";
    ClickAt(100, 30);
    EXPECT_EQ(Drawn().curves.size(), 1u) << "an edge under the pointer comes alone";
}
