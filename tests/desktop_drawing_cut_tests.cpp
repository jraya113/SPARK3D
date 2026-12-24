// Break Out, Slice and Crop with real clicks, and the notes that measure holes, threads and chamfers.

#include "desktop_drawing_fixture.hpp"

#include "spark3d/drawing/feature_notes.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <QDialog>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

namespace {

using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::drawing::DimensionStandard;
using spark3d::drawing::NoteKind;

class DrawingCutTest : public DesktopDrawingTest {
protected:
    DrawingCutTest() { Canvas().resize(1200, 850); }

    void Key(int key) {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
        QApplication::sendEvent(&Canvas(), &press);
    }
    const auto& Lines(int view) {
        lines_ = Canvas().CurrentModel().Geometry(TheSheet(), *FindView(TheSheet(), view));
        return *lines_;
    }
    std::string NoteText(std::size_t index) {
        const auto& note = TheSheet().notes.at(index);
        return spark3d::drawing::TextOf(note, Lines(note.view), 1.0, DimensionStandard::Asme).value_or("lost");
    }
    /// The middle of a view in its own coordinates.
    Vec2 Middle(int view) { return Lines(view).Center(); }

private:
    std::shared_ptr<const spark3d::drawing::ViewGeometry> lines_;
};

TEST_F(DrawingCutTest, BreakOutAsksForItsDepth) {
    const int top = AddTopView();
    const Vec2 middle = Middle(top);
    const auto draw = [&]() {
        Click(QStringLiteral("breakOutButton"));
        ClickAt(At(top, middle.u, middle.v)); // The view
        ClickAt(At(top, middle.u - 10, middle.v - 8));
        ClickAt(At(top, middle.u + 10, middle.v - 8));
        ClickAt(At(top, middle.u + 10, middle.v + 8));
        ClickAt(At(top, middle.u - 10, middle.v + 8));
    };
    draw();
    WithPanel([&]() { ClickAt(At(top, middle.u - 10, middle.v - 8)); QApplication::processEvents(); }, // The first point closes it.
              [&](QDialog& panel) {
                  EXPECT_FALSE(Canvas().Graphics().strokes.empty());
                  Accept(panel, {{"how", 1}, {"depth", 5.0}});
              });
    ASSERT_EQ(FindView(TheSheet(), top)->breakOuts.size(), 1U);
    EXPECT_EQ(FindView(TheSheet(), top)->breakOuts[0].depth, 5.0);
    EXPECT_FALSE(Lines(top).cuts.empty());
    EXPECT_EQ(Canvas().CurrentTool(), DrawingCanvas::Tool::Select);

    draw();
    WithPanel([&]() { Key(Qt::Key_Return); QApplication::processEvents(); }, [&](QDialog& panel) { panel.reject(); });
    EXPECT_EQ(FindView(TheSheet(), top)->breakOuts.size(), 1U) << "Cancel leaves the sheet as it was";

    Edit(top, {{"breakOuts", 0}});
    EXPECT_TRUE(FindView(TheSheet(), top)->breakOuts.empty());
}

TEST_F(DrawingCutTest, EscapeTakesPointsOfABreakOutBack) {
    const int top = AddTopView();
    const Vec2 middle = Middle(top);
    Click(QStringLiteral("breakOutButton"));
    ClickAt(At(top, middle.u, middle.v));
    ClickAt(At(top, middle.u, middle.v));
    ClickAt(At(top, middle.u + 9, middle.v));
    Key(Qt::Key_Return);
    EXPECT_EQ(Canvas().CurrentTool(), DrawingCanvas::Tool::BreakOut) << "Two points enclose nothing";
    for (int i = 0; i < 4; ++i) {
        Key(Qt::Key_Escape);
    }
    EXPECT_EQ(Canvas().CurrentTool(), DrawingCanvas::Tool::Select);
    EXPECT_TRUE(FindView(TheSheet(), top)->breakOuts.empty());
}

TEST_F(DrawingCutTest, CropKeepsWhatIsInsideTheFrame) {
    const int top = AddTopView();
    const Vec2 middle = Middle(top);
    Click(QStringLiteral("cropViewButton"));
    ClickAt(At(top, middle.u, middle.v));
    ClickAt(At(top, middle.u, middle.v));
    ClickAt(At(top, middle.u + 0.5, middle.v + 0.5));
    EXPECT_FALSE(FindView(TheSheet(), top)->crop) << "Too small";
    ClickAt(At(top, middle.u + 40, middle.v + 25));
    ASSERT_TRUE(FindView(TheSheet(), top)->crop) << status;
    EXPECT_NEAR(Lines(top).low.u, middle.u, 0.2);
    EXPECT_NEAR(Lines(top).high.v, middle.v + 25, 0.2);
    Edit(top, {{"crop", 0}});
    EXPECT_FALSE(FindView(TheSheet(), top)->crop);
}

TEST_F(DrawingCutTest, SlicesComeFromLinesInAnotherView) {
    AddFourViews();
    const auto views = TheSheet().views;
    const int front = views[0].id;
    const auto side = std::find_if(views.begin(), views.end(), [](const View& view) { return view.direction.u > 0.9; });
    ASSERT_NE(side, views.end());
    const Vec2 middle = Middle(front);
    Click(QStringLiteral("sliceViewButton"));
    ClickAt(At(side->id, Middle(side->id).u, Middle(side->id).v));
    ClickAt(At(side->id, Middle(side->id).u, Middle(side->id).v));
    EXPECT_TRUE(FindView(TheSheet(), side->id)->slices.empty()) << "The line belongs in another view";
    ClickAt(At(front, middle.u, middle.v + 15));
    ClickAt(At(front, middle.u, middle.v - 15));
    ASSERT_EQ(FindView(TheSheet(), side->id)->slices.size(), 1U) << status;
    EXPECT_EQ(Lines(side->id).error, "");
    EXPECT_EQ(Lines(side->id).cuts.size(), 1U);
    EXPECT_EQ(Canvas().CurrentTool(), DrawingCanvas::Tool::Slice) << "More lines may follow";
    Key(Qt::Key_Return);
    EXPECT_EQ(Canvas().CurrentTool(), DrawingCanvas::Tool::Select);
    Edit(side->id, {{"slices", 0}});
    EXPECT_TRUE(FindView(TheSheet(), side->id)->slices.empty());
}

TEST_F(DrawingCutTest, HoleNotesNameTheThread) {
    // A hole for M8 from above, with the thread only noted.
    const auto body = session.ListBodies().front().id;
    const auto faces = session.ListFaces(body);
    const auto highest = std::max_element(faces.begin(), faces.end(), [](const auto& a, const auto& b) { return a.info.centroid.z < b.info.centroid.z; });
    FeatureNode hole;
    hole.type = FeatureType::Hole;
    hole.name = "Hole";
    hole.targetBodyId = body;
    hole.targetFaceId = highest->id;
    hole.parameters = {{"diameter", 6.8}, {"depth", 15.0}};
    ASSERT_TRUE(session.AddFeature(hole).ok);
    std::string wall;
    for (const auto& face : session.ListFaces(body)) {
        const auto cylinder = spark3d::kernel::DescribeCylinderFace(session.GetBodyShape(body).value, face.currentIndex);
        if (cylinder && std::abs(cylinder.value.radius - 3.4) < 1.0e-6) {
            wall = face.id;
        }
    }
    ASSERT_FALSE(wall.empty());
    FeatureNode thread;
    thread.type = FeatureType::Thread;
    thread.name = "Thread";
    thread.targetBodyId = body;
    thread.targetFaceId = wall;
    thread.parameters = {{"pitch", 1.25}, {"length", 12.0}, {"modeled", 0.0}};
    const auto threaded = session.AddFeature(thread);
    ASSERT_TRUE(threaded.ok) << threaded.error;
    workspace.RefreshFromDocument();

    const int top = AddTopView();
    ASSERT_EQ(Lines(top).holes.size(), 1U);
    const Vec2 at = Lines(top).holes[0].at;
    Click(QStringLiteral("holeNoteButton"));
    ClickAt(At(top, at.u + 20.0, at.v)); // Nothing is here.
    ClickAt(At(top, at.u + 3.4, at.v));
    ClickAt(At(top, at.u + 50.0, at.v + 40.0));
    ASSERT_EQ(TheSheet().notes.size(), 1U) << status;
    EXPECT_EQ(TheSheet().notes[0].kind, NoteKind::Hole);
    EXPECT_NE(NoteText(0).find("Ø6.8"), std::string::npos) << NoteText(0);
    EXPECT_NE(NoteText(0).find("\nM8x1.25"), std::string::npos) << NoteText(0);
    EXPECT_EQ(Canvas().CurrentTool(), DrawingCanvas::Tool::HoleNote);
}

TEST_F(DrawingCutTest, ChamferNotesAreMeasured) {
    const auto body = session.ListBodies().front().id;
    const auto edges = session.ListEdges(body);
    // The upper edge at the right, along y
    const auto corner = std::max_element(edges.begin(), edges.end(), [](const auto& a, const auto& b) {
        return a.info.midpoint.x + a.info.midpoint.z < b.info.midpoint.x + b.info.midpoint.z;
    });
    FeatureNode chamfer;
    chamfer.type = FeatureType::Chamfer;
    chamfer.name = "Chamfer";
    chamfer.targetBodyId = body;
    chamfer.targetEdgeIds = {corner->id};
    chamfer.parameters = {{"distance", 3.0}};
    const auto made = session.AddFeature(chamfer);
    ASSERT_TRUE(made.ok) << made.error;
    workspace.RefreshFromDocument();

    ClickAndAccept(QStringLiteral("baseViewsButton"), {{"orientation", 0}, {"scale", 6}});
    const int front = TheSheet().views.back().id;
    const Vec2 high = Lines(front).high;
    Click(QStringLiteral("chamferNoteButton"));
    ClickAt(At(front, high.u - 1.5, high.v - 1.5));
    ClickAt(At(front, high.u - 20.0, high.v));
    ClickAt(At(front, high.u + 25.0, high.v + 25.0));
    ASSERT_EQ(TheSheet().notes.size(), 1U) << status;
    EXPECT_EQ(NoteText(0), "3 X 45°");

    // Words can stand around the size.
    WithPanel([&]() { emit Canvas().EditRequested(TheSheet().notes[0].id); }, [&](QDialog& panel) {
        panel.findChild<QPlainTextEdit*>(QStringLiteral("text"))->setPlainText(QStringLiteral("<NOTE> TYP"));
        panel.accept();
    });
    EXPECT_EQ(NoteText(0), "3 X 45° TYP");
}

TEST_F(DrawingCutTest, AChamferOnATurnedPartGetsANote) {
    FeatureNode rod;
    rod.type = FeatureType::Cylinder;
    rod.origin = {200.0, 0.0, 0.0};
    rod.direction = {1.0, 0.0, 0.0};
    rod.parameters = {{"radius", 15}, {"height", 40}};
    const auto added = session.AddFeature(rod);
    ASSERT_TRUE(added.ok) << added.error;
    FeatureNode chamfer;
    chamfer.type = FeatureType::Chamfer;
    chamfer.targetBodyId = added.affectedBodyIds.at(0);
    for (const auto& edge : session.ListEdges(chamfer.targetBodyId)) {
        if (edge.info.radius > 0.0 && std::abs(edge.info.center.x - 240.0) < 1.0e-6) {
            chamfer.targetEdgeIds = {edge.id};
        }
    }
    chamfer.parameters = {{"distance", 3.0}};
    const auto made = session.AddFeature(chamfer);
    ASSERT_TRUE(made.ok) << made.error;
    workspace.RefreshFromDocument();
    ClickAndAccept(QStringLiteral("baseViewsButton"), {{"orientation", 0}, {"scale", 6}});
    const int front = TheSheet().views.back().id;
    const double right = Lines(front).high.u; // The end of the rod
    Click(QStringLiteral("chamferNoteButton"));
    ClickAt(At(front, right - 1.5, -13.5));
    ClickAt(At(front, right - 20.0, -15.0));
    ClickAt(At(front, right + 20.0, -30.0));
    ASSERT_EQ(TheSheet().notes.size(), 1U) << status;
    EXPECT_EQ(NoteText(0), "3 X 45\u00b0");
}

TEST_F(DrawingCutTest, ACurveTakesABalloonButNotTheNumberOfASize) {
    // Seen at a slant, the rim of a rod is a curve that no dimension can hold on to.
    FeatureNode rod;
    rod.type = FeatureType::Cylinder;
    rod.origin = {120.0, 20.0, 0.0};
    rod.direction = {0.6, 0.0, 0.8};
    rod.parameters = {{"radius", 15}, {"height", 40}};
    const auto added = session.AddFeature(rod);
    ASSERT_TRUE(added.ok) << added.error;
    workspace.RefreshFromDocument();
    const int top = AddTopView();
    const auto& lines = Lines(top);
    const auto curve = std::find_if(lines.edges.begin(), lines.edges.end(), [](const auto& e) { return e.visible && e.kind == spark3d::drawing::SourceEdge::Kind::Other; });
    ASSERT_NE(curve, lines.edges.end());
    const auto visible = std::find_if(curve->points.begin(), curve->points.end(), [&](const Vec2& p) { return p.v > 25.0 && spark3d::drawing::PickEdge(lines, p, 0.1, false) == &*curve; });
    ASSERT_NE(visible, curve->points.end());
    const Vec2 on = *visible;

    Click(QStringLiteral("drawingDimensionButton"));
    ClickAt(At(top, 0, 12));
    ClickAt(At(top, on.u, on.v));
    EXPECT_TRUE(TheSheet().dimensions.empty()) << "the click was not meant as the place of the number";
    EXPECT_NE(status.find("cannot hold on"), std::string::npos) << status;
    ClickAt(At(top, 60, 12)); // The first edge is still chosen.
    ClickAt(At(top, 30, -14));
    ASSERT_EQ(TheSheet().dimensions.size(), 1U) << status;
    Key(Qt::Key_Escape);

    Click(QStringLiteral("balloonButton"));
    ClickAt(At(top, on.u, on.v));
    ClickAt(At(top, on.u + 20, on.v + 40));
    Key(Qt::Key_Escape);
    ASSERT_EQ(TheSheet().symbols.size(), 1U) << status;
    EXPECT_TRUE(Canvas().Graphics().lost.empty());
}

TEST_F(DrawingCutTest, TheCircleOfTheHolesTakesASize) {
    for (int i = 0; i < 6; ++i) {
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = session.ListBodies()[0].id;
        hole.targetFaceId = Face(hole.targetBodyId, up);
        hole.parameters = {{"diameter", 4}, {"throughAll", 1}, {"offsetU", 14.0 * std::cos(i * 1.0471975511965976)}, {"offsetV", 14.0 * std::sin(i * 1.0471975511965976)}};
        const auto added = session.AddFeature(hole);
        ASSERT_TRUE(added.ok) << added.error;
    }
    workspace.RefreshFromDocument();
    const int top = AddTopView();
    const auto& rings = Lines(top).holeCircles;
    ASSERT_EQ(rings.size(), 1U);
    const auto& hole = Lines(top).marks[0].at;
    const double angle = std::atan2(hole.v - rings[0].center.v, hole.u - rings[0].center.u) + 0.5; // Half way to the next hole
    const Vec2 between{rings[0].center.u + 14.0 * std::cos(angle), rings[0].center.v + 14.0 * std::sin(angle)};
    std::string first;
    const auto measure = [&]() {
        Click(QStringLiteral("drawingDimensionButton"));
        ClickAt(At(top, between.u, between.v));
        first = status;
        ClickAt(At(top, 80, 50));
        first += " | " + status;
        Key(Qt::Key_Escape);
        Key(Qt::Key_Escape);
    };
    measure();
    EXPECT_TRUE(TheSheet().dimensions.empty()) << "nobody sees the circle yet";
    ClickAndAccept(QStringLiteral("autoCentersButton"), {{"patterns", 1}});
    ASSERT_TRUE(FindView(TheSheet(), top)->centers.patterns);
    measure();
    ASSERT_EQ(TheSheet().dimensions.size(), 1U) << first;
    EXPECT_EQ(TheSheet().dimensions[0].kind, DimensionKind::Diameter);
}

TEST_F(DrawingCutTest, ADiameterSignIsOneClick) {
    const int top = AddTopView();
    Click(QStringLiteral("drawingDimensionButton"));
    ClickAt(At(top, 0, 12));
    ClickAt(At(top, 60, 12));
    ClickAt(At(top, 30, -14));
    ASSERT_EQ(TheSheet().dimensions.size(), 1U) << status;
    WithPanel([&]() { emit Canvas().EditRequested(TheSheet().dimensions[0].id); }, [&](QDialog& panel) {
        panel.findChild<QPushButton*>(QStringLiteral("diameterSign"))->click();
        Accept(panel); });
    EXPECT_EQ(TheSheet().dimensions[0].prefix, "\u00d8");
}

} // namespace
