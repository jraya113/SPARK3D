#include "spark3d/document/document_session.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <gtest/gtest.h>

#include <vtkCallbackCommand.h>
#include <vtkCommand.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkNew.h>
#include <vtkRenderer.h>
#include <vtkRendererCollection.h>

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QPoint>
#include <QTest>
#include <QWidget>

#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace spark3d;
using viewport::NavigationTool;
using viewport::SelectionFilter;
using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

/// A box from 0 to 100, 60 and 40, seen from above. The view stays hidden, because it needs OpenGL
/// to draw itself.
class ViewportSelectTest : public ::testing::Test {
protected:
    ViewportSelectTest() {
        AddBox("body_1", 0.0);
        view.resize(800, 600);
        view.renderWindow()->SetSize(800, 600); // Otherwise it has a size only once it is drawn.
        view.SetMouseStyle(viewport::MouseStyle::Cad);
        view.SyncDocument(session);
        view.SetStandardView(viewport::StandardView::Top);
        view.SetSelectionFilter(SelectionFilter::Faces);
        QObject::connect(&view, &viewport::ViewportWidget::SelectionChanged, &view, [this]() { ++changes; });
        QObject::connect(&view, &viewport::ViewportWidget::ItemActivated, &view,
                         [this](const SelectionInfo& item) { activated.push_back(item); });
        QObject::connect(&view, &viewport::ViewportWidget::BodyDragStarted, &view,
                         [this](const std::string& id) { dragged.push_back(id); });
        QObject::connect(&view, &viewport::ViewportWidget::DatumPicked, &view, [this](const std::string& id) { datums.push_back(id); });
    }

    void AddBox(const std::string& id, double x) {
        document::FeatureNode box;
        box.id = "feature_" + id;
        box.type = document::FeatureType::Box;
        box.outputBodyId = id;
        box.origin = {x, 0.0, 0.0};
        box.parameters = {{"dx", 100.0}, {"dy", 60.0}, {"dz", 40.0}};
        const auto res = session.AddFeature(box);
        ASSERT_TRUE(res.ok) << res.error;
    }

    /// Where a point of the top of the box is in the view.
    QPoint At(double x, double y, double z = 40.0) {
        auto* renderer = view.renderWindow()->GetRenderers()->GetFirstRenderer();
        renderer->SetWorldPoint(x, y, z, 1.0);
        renderer->WorldToDisplay();
        const double* at = renderer->GetDisplayPoint();
        return QPointF(at[0], view.height() - 1.0 - at[1]).toPoint();
    }

    void Send(QEvent::Type type, const QPoint& at, Qt::MouseButton button, Qt::MouseButtons held, Qt::KeyboardModifiers keys = {}) {
        QMouseEvent event(type, at, view.mapToGlobal(at), button, held, keys);
        QApplication::sendEvent(&view, &event);
    }

    void Press(const QPoint& at, Qt::KeyboardModifiers keys = {}) { Send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton, keys); }
    void MoveTo(const QPoint& at, Qt::KeyboardModifiers keys = {}) { Send(QEvent::MouseMove, at, Qt::NoButton, Qt::LeftButton, keys); }
    void Release(const QPoint& at, Qt::KeyboardModifiers keys = {}) { Send(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton, keys); }

    void Click(const QPoint& at, Qt::KeyboardModifiers keys = {}) {
        Press(at, keys);
        Release(at, keys);
    }

    void DoubleClick(const QPoint& at) {
        Click(at);
        Send(QEvent::MouseButtonDblClick, at, Qt::LeftButton, Qt::LeftButton);
        Release(at);
    }

    void Drag(const QPoint& from, const QPoint& to, Qt::KeyboardModifiers keys = {}) {
        Press(from, keys);
        MoveTo((from + to) / 2, keys);
        MoveTo(to, keys);
        Release(to, keys);
    }

    /// The window that is drawn while the mouse drags it, or null.
    QWidget* Box() {
        auto* box = view.findChild<QWidget*>(QStringLiteral("selectionWindow"));
        return box && !box->isHidden() ? box : nullptr;
    }

    std::string FaceId(const kernel::Vec3& normal, const std::string& bodyId = "body_1") const {
        for (const auto& face : session.ListFaces(bodyId)) {
            const auto& n = face.info.normal;
            if (n.x * normal.x + n.y * normal.y + n.z * normal.z > 0.9) {
                return face.id;
            }
        }
        return {};
    }

    std::set<std::string> Selected() const {
        std::set<std::string> ids;
        for (const auto& item : view.SelectedItems()) {
            ids.insert(item.subId.empty() ? item.bodyId : item.subId);
        }
        return ids;
    }

    document::DocumentSession session;
    viewport::ViewportWidget view;
    int changes = 0;
    std::vector<SelectionInfo> activated;
    std::vector<std::string> dragged;
    std::vector<std::string> datums;
};

TEST_F(ViewportSelectTest, ADragToTheRightSelectsWhatIsInsideTheWindow) {
    const QPoint from = At(-5, 65);
    const QPoint to = At(50, -5);
    ASSERT_GT(to.x(), from.x());
    Press(from);
    EXPECT_EQ(Box(), nullptr);
    EXPECT_FALSE(view.IsSelectingWithWindow());
    MoveTo(from + QPoint(40, 30));
    ASSERT_NE(Box(), nullptr);
    EXPECT_TRUE(view.IsSelectingWithWindow());
    EXPECT_FALSE(Box()->property("touching").toBool());
    EXPECT_EQ(Box()->geometry(), QRect(from, QSize(40, 30)));
    MoveTo(to);
    EXPECT_EQ(changes, 0) << "nothing is selected before the button is let go";
    Release(to);
    EXPECT_EQ(Box(), nullptr);
    EXPECT_FALSE(view.IsSelectingWithWindow());
    EXPECT_EQ(changes, 1);
    EXPECT_EQ(Selected(), std::set<std::string>{FaceId({-1, 0, 0})});
    EXPECT_TRUE(dragged.empty()) << "bodies are not dragged unless that is turned on";
}

TEST_F(ViewportSelectTest, ADragToTheLeftAlsoSelectsWhatTheWindowTouches) {
    const QPoint from = At(50, -5);
    const QPoint to = At(-5, 65);
    Press(from);
    MoveTo(from + QPoint(30, 0)); // First to the right
    ASSERT_NE(Box(), nullptr);
    EXPECT_FALSE(Box()->property("touching").toBool());
    MoveTo(to); // The look follows the pointer.
    EXPECT_TRUE(Box()->property("touching").toBool());
    Release(to);
    EXPECT_EQ(changes, 1);
    EXPECT_EQ(Selected(), (std::set<std::string>{FaceId({-1, 0, 0}), FaceId({0, 0, 1}), FaceId({0, 0, -1}), FaceId({0, 1, 0}), FaceId({0, -1, 0})}));

    // A window in the middle of the top touches it, and the bottom behind it. It starts on the body.
    Drag(At(55, 25), At(45, 35));
    EXPECT_EQ(Selected(), (std::set<std::string>{FaceId({0, 0, 1}), FaceId({0, 0, -1})}));
    // To the right there is nothing inside it, which empties the selection.
    Drag(At(45, 35), At(55, 25));
    EXPECT_TRUE(view.SelectedItems().empty());
    EXPECT_EQ(changes, 3);

    view.SetSelectionFilter(SelectionFilter::Bodies);
    Drag(At(55, 25), At(45, 35));
    ASSERT_EQ(view.SelectedItems().size(), 1u);
    EXPECT_EQ(view.CurrentSelection().kind, SelectionKind::Body);
}

TEST_F(ViewportSelectTest, AWindowAddsWithCtrlOrShiftAndWhileClicksAdd) {
    Click(At(50, 30));
    ASSERT_EQ(Selected(), std::set<std::string>{FaceId({0, 0, 1})});
    changes = 0;
    Drag(At(-5, 65), At(50, -5), Qt::ControlModifier);
    EXPECT_EQ(Selected(), (std::set<std::string>{FaceId({0, 0, 1}), FaceId({-1, 0, 0})}));
    EXPECT_EQ(changes, 1);
    // What is selected already stays selected.
    Drag(At(105, 65), At(-5, -5), Qt::ShiftModifier);
    EXPECT_EQ(view.SelectedItems().size(), 6u);
    EXPECT_EQ(view.SelectedItems().front().subId, FaceId({0, 0, 1}));

    Drag(At(-5, 65), At(50, -5));
    EXPECT_EQ(Selected(), std::set<std::string>{FaceId({-1, 0, 0})});
    view.SetClicksAdd(true, true);
    Drag(At(50, 65), At(105, -5));
    EXPECT_EQ(Selected(), (std::set<std::string>{FaceId({-1, 0, 0}), FaceId({1, 0, 0})}));
}

TEST_F(ViewportSelectTest, ThereIsNoWindowWhenOneItemIsAskedFor) {
    Click(At(50, 30));
    changes = 0;
    EXPECT_TRUE(view.WindowSelect());
    view.SetWindowSelect(false);
    Press(At(-5, 65));
    MoveTo(At(50, -5));
    EXPECT_EQ(Box(), nullptr);
    Release(At(50, -5));
    EXPECT_EQ(changes, 0);
    EXPECT_EQ(Selected(), std::set<std::string>{FaceId({0, 0, 1})});
}

TEST_F(ViewportSelectTest, EscEndsTheWindowAndASmallMoveIsAClick) {
    Press(At(-5, 65));
    MoveTo(At(50, -5));
    ASSERT_NE(Box(), nullptr);
    QKeyEvent ask(QEvent::ShortcutOverride, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &ask);
    EXPECT_TRUE(ask.isAccepted()) << "or a shortcut of the main window would take the key";
    QTest::keyClick(&view, Qt::Key_Escape);
    EXPECT_EQ(Box(), nullptr);
    EXPECT_FALSE(view.IsSelectingWithWindow());
    MoveTo(At(60, -5));
    EXPECT_EQ(Box(), nullptr);
    Release(At(60, -5));
    EXPECT_EQ(changes, 0);
    EXPECT_TRUE(view.SelectedItems().empty());
    QKeyEvent other(QEvent::ShortcutOverride, Qt::Key_Escape, Qt::NoModifier);
    other.ignore();
    QApplication::sendEvent(&view, &other);
    EXPECT_FALSE(other.isAccepted());

    const QPoint face = At(50, 30);
    Press(face);
    MoveTo(face + QPoint(2, 1));
    EXPECT_EQ(Box(), nullptr);
    Release(face + QPoint(2, 1));
    EXPECT_EQ(Selected(), std::set<std::string>{FaceId({0, 0, 1})});
    EXPECT_EQ(changes, 1);
}

TEST_F(ViewportSelectTest, ADragOnABodyMovesItOnlyWhereBodiesAreDragged) {
    view.SetSelectionFilter(SelectionFilter::Bodies);
    EXPECT_FALSE(view.BodiesDraggable());
    view.SetBodiesDraggable(true);
    Press(At(50, 30));
    MoveTo(At(70, 30));
    EXPECT_EQ(Box(), nullptr);
    Release(At(70, 30));
    EXPECT_EQ(dragged, std::vector<std::string>{"body_1"});
    EXPECT_EQ(changes, 0);
    // From empty space the drag is a window.
    Press(At(105, 65));
    MoveTo(At(-5, -5));
    EXPECT_NE(Box(), nullptr);
    Release(At(-5, -5));
    EXPECT_EQ(dragged.size(), 1u);
    EXPECT_EQ(Selected(), std::set<std::string>{"body_1"});

    // The tablet grabs a body with a finger, as before.
    view.SetBodiesDraggable(false);
    view.GrabBody(At(50, 30).x(), At(50, 30).y(), {"body_1"});
    view.DragOrOrbit(At(60, 30).x(), At(60, 30).y(), 5.0, 0.0);
    view.DropBody();
    EXPECT_EQ(dragged.size(), 2u);
}

TEST_F(ViewportSelectTest, TheFarRimOfARoundPartCannotBePicked) {
    document::FeatureNode round;
    round.id = "feature_round";
    round.type = document::FeatureType::Cylinder;
    round.outputBodyId = "round";
    round.origin = {300.0, 0.0, 0.0};
    round.parameters = {{"radius", 30.0}, {"height", 40.0}};
    const auto made = session.AddFeature(round);
    ASSERT_TRUE(made.ok) << made.error;
    view.SyncDocument(session);
    view.RestoreCameraState(viewport::FacingCamera(view.CaptureCameraState(), {300.0, 0.0, 20.0}, {0.0, -1.0, 0.7}, {0.0, 0.0, 1.0}));
    view.SetPickRadius(4.0);
    const auto kindAt = [&](double y, double z) {
        const QPoint at = At(300.0, y, z);
        return view.ItemAt(at.x(), at.y(), SelectionFilter::FacesAndEdges).kind;
    };
    EXPECT_EQ(kindAt(-30.0, 0.0), SelectionKind::Edge) << "the near side of the lower rim";
    EXPECT_EQ(kindAt(30.0, 0.0), SelectionKind::Face) << "its far side is behind the part";
    EXPECT_EQ(kindAt(30.0, 40.0), SelectionKind::Edge) << "all of the upper rim is seen";
    EXPECT_EQ(kindAt(-30.0, 40.0), SelectionKind::Edge);
}

TEST_F(ViewportSelectTest, ANavigationToolKeepsTheDrag) {
    Click(At(50, 30));
    changes = 0;
    view.SetNavigationTool(NavigationTool::ZoomWindow);
    Press(At(-5, 65));
    MoveTo(At(50, -5));
    EXPECT_EQ(Box(), nullptr);
    EXPECT_FALSE(view.IsSelectingWithWindow());
    Release(At(50, -5));
    EXPECT_EQ(changes, 0);
    EXPECT_EQ(view.CurrentNavigationTool(), NavigationTool::None);
    view.SetNavigationTool(NavigationTool::Pan);
    Drag(At(-5, 65), At(50, -5));
    EXPECT_EQ(changes, 0);
}

TEST_F(ViewportSelectTest, ADoubleClickActivatesTheItemThatTheFirstClickSelected) {
    const QPoint face = At(50, 30);
    DoubleClick(face);
    ASSERT_EQ(activated.size(), 1u);
    EXPECT_EQ(activated[0].subId, FaceId({0, 0, 1}));
    EXPECT_EQ(changes, 1) << "the second click picks nothing";
    EXPECT_EQ(Selected(), std::set<std::string>{FaceId({0, 0, 1})});

    DoubleClick(At(-20, -20));
    EXPECT_EQ(activated.size(), 1u) << "nothing is there";
    view.SetNavigationTool(NavigationTool::Pan);
    Send(QEvent::MouseButtonDblClick, face, Qt::LeftButton, Qt::LeftButton);
    Release(face);
    EXPECT_EQ(activated.size(), 1u);
    view.SetNavigationTool(NavigationTool::None);

    // While clicks add, two quick clicks are two clicks: the item goes in and out again.
    view.ClearSelection();
    view.SetClicksAdd(true);
    DoubleClick(face);
    EXPECT_EQ(activated.size(), 1u);
    EXPECT_TRUE(view.SelectedItems().empty());
}

TEST_F(ViewportSelectTest, APreselectedItemStaysOutlinedUntilTheMouseMovesInTheView) {
    const SelectionInfo face = view.ItemAt(At(50, 30).x(), At(50, 30).y(), SelectionFilter::Faces);
    ASSERT_EQ(face.kind, SelectionKind::Face);
    // The pointer is on its way to a list beside the view.
    Send(QEvent::MouseMove, At(-20, -20), Qt::NoButton, Qt::NoButton);
    view.Preselect(face);
    EXPECT_EQ(view.OutlinedItem(), face);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(&view, &leave);
    QTest::qWait(60);
    EXPECT_EQ(view.OutlinedItem(), face) << "the timer of the pointer leaves it alone";

    Send(QEvent::MouseMove, At(-20, -20), Qt::NoButton, Qt::NoButton);
    QTest::qWait(60);
    EXPECT_EQ(view.OutlinedItem().kind, SelectionKind::None);
    view.Preselect(face);
    view.Preselect({});
    EXPECT_EQ(view.OutlinedItem().kind, SelectionKind::None);
    Send(QEvent::MouseMove, At(50, 30), Qt::NoButton, Qt::NoButton);
    QTest::qWait(60);
    EXPECT_EQ(view.OutlinedItem(), face) << "the pointer outlines again";
}

TEST_F(ViewportSelectTest, ListsWhatIsUnderAPointAndKnowsWhereACornerIs) {
    const QPoint middle = At(50, 30);
    const auto faces = view.ItemsUnder(middle.x(), middle.y(), SelectionFilter::Faces);
    ASSERT_EQ(faces.size(), 2u);
    EXPECT_EQ(faces[0].subId, FaceId({0, 0, 1}));
    EXPECT_EQ(faces[1].subId, FaceId({0, 0, -1}));

    view.SetSelectionFilter(SelectionFilter::Everything);
    Click(At(100, 60));
    ASSERT_EQ(view.CurrentSelection().kind, SelectionKind::Vertex);
    const auto corner = view.VertexPoint(view.CurrentSelection());
    ASSERT_TRUE(corner);
    EXPECT_NEAR(corner->x, 100.0, 1.0e-9);
    EXPECT_NEAR(corner->y, 60.0, 1.0e-9);
    EXPECT_NEAR(corner->z, 40.0, 1.0e-9);
    // A window gives faces and edges, and no corners.
    Drag(At(-5, 65), At(105, -5));
    EXPECT_EQ(view.SelectedItems().size(), 18u);
}

TEST_F(ViewportSelectTest, AnAxisOfTheOriginIsPickedWithEverything) {
    view.SetSelectionFilter(SelectionFilter::Everything);
    Click(At(50, 30));
    EXPECT_EQ(view.CurrentSelection().kind, SelectionKind::Face);
    Click(At(-20, 0, 0.0));
    EXPECT_EQ(datums, std::vector<std::string>{"origin/x"});
    EXPECT_EQ(view.SelectedDatum(), "origin/x");
    EXPECT_TRUE(view.SelectedItems().empty());
}

TEST_F(ViewportSelectTest, OneCommandDrawsOnePicture) {
    view.show();
    if (!QTest::qWaitForWindowExposed(&view) || !view.context() || !view.context()->isValid()) {
        GTEST_SKIP() << "This computer has no OpenGL";
    }
    QTest::qWait(100);
    int pictures = 0;
    vtkNew<vtkCallbackCommand> count;
    count->SetClientData(&pictures);
    count->SetCallback([](vtkObject*, unsigned long, void* data, void*) { ++*static_cast<int*>(data); });
    const auto tag = view.renderWindow()->AddObserver(vtkCommand::EndEvent, count);

    const SelectionInfo top{SelectionKind::Face, "body_1", FaceId({0.0, 0.0, 1.0}), -1, {}};
    view.SetSelectedItems({top});
    view.SetSelectedItems({});
    view.SetCenterMark(kernel::Vec3{1.0, 2.0, 3.0});
    EXPECT_EQ(pictures, 0) << "the command still goes on";
    QTest::qWait(100);
    EXPECT_EQ(pictures, 1);

    view.SetCenterMark({});
    EXPECT_FALSE(view.Picture().isNull());
    EXPECT_GE(pictures, 2) << "a picture for a file shows the last change";
    view.renderWindow()->RemoveObserver(tag);
}

TEST_F(ViewportSelectTest, ConstrainedOrbitKeepsTheModelUpright) {
    // How far the right side of the screen points up or down in the model.
    const auto tilt = [this]() {
        const auto camera = view.CaptureCameraState();
        const auto& from = camera.position;
        const auto& to = camera.focalPoint;
        const auto& up = camera.viewUp;
        return std::abs((to[0] - from[0]) * up[1] - (to[1] - from[1]) * up[0]);
    };
    view.SetStandardView(viewport::StandardView::Isometric);
    view.RollBy(20.0);
    EXPECT_GT(tilt(), 1.0);
    const auto before = view.CaptureCameraState().position;
    view.SetNavigationTool(NavigationTool::ConstrainedOrbit);
    Drag({300, 300}, {420, 340});
    EXPECT_LT(tilt(), 1.0e-6);
    EXPECT_NE(view.CaptureCameraState().position, before);

    // It stops above the model instead of going over the top.
    Drag({300, 100}, {300, 590});
    Drag({300, 100}, {300, 590});
    const auto above = view.CaptureCameraState();
    EXPECT_NEAR(above.position[0], above.focalPoint[0], 1.0e-6);
    EXPECT_GT(above.position[2], above.focalPoint[2]);
    EXPECT_EQ(changes, 0) << "dragging selects nothing";
}

} // namespace
