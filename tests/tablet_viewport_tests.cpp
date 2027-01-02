#include "spark3d/document/document_session.hpp"
#include "spark3d/kernel/program_end.hpp"
#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"
#include "spark3d/ui/tablet/tablet_workspace.hpp"
#include "spark3d/viewport/camera_math.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QMouseEvent>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QPointingDevice>
#include <QQuickItem>
#include <QQuickVTKItem.h>
#include <QQuickWidget>
#include <QScopeGuard>
#include <QStyleHints>
#include <QTest>
#include <QtTest/qtesttouch.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace spark3d;
using ui::tablet::TabletView;
using ui::tablet::TabletWorkspace;
using viewport::SelectionKind;

namespace {

bool HasOpenGl() {
    QOffscreenSurface surface;
    surface.create();
    QOpenGLContext context;
    return context.create() && context.makeCurrent(&surface);
}

bool WaitFor(const std::function<bool()>& done, int timeoutMs = 5000) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

/// The Android layout of the tablet workspace: the model is drawn by a Qt Quick item.
class TabletViewportTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (!HasOpenGl()) {
            GTEST_SKIP() << "needs an OpenGL context";
        }
        document::FeatureNode box;
        box.id = "seed";
        box.type = document::FeatureType::Box;
        box.outputBodyId = "body_1";
        box.parameters = {{"dx", 100.0}, {"dy", 60.0}, {"dz", 40.0}};
        ASSERT_TRUE(session_.AddFeature(box).ok);

        workspace_ = std::make_unique<TabletWorkspace>(session_, nullptr, TabletView::QuickItem);
        ASSERT_NE(workspace_->QuickViewport(), nullptr);
        shared_ = new viewport::ViewportWidget;
        workspace_->AttachViewport(shared_);
        QObject::connect(workspace_.get(), &TabletWorkspace::DocumentMutated, [this]() { SyncAll(); });
        workspace_->resize(800, 600);
        workspace_->show();
    }

    void SyncAll() {
        shared_->SyncDocument(session_);
        workspace_->SyncDocument();
    }

    /// True when the middle of the picture is mostly darker than the white background with the thin lines of the grid.
    bool ShowsModel() {
        const QImage image = workspace_->findChild<QQuickWidget*>()->grabFramebuffer();
        std::vector<int> row;
        for (int x = image.width() / 4; x < image.width() * 3 / 4; ++x) {
            row.push_back(qGray(image.pixel(x, image.height() / 2)));
        }
        std::sort(row.begin(), row.end());
        return row[row.size() / 2] < 225;
    }

    void Mouse(QEvent::Type type, QPointF pos, Qt::MouseButtons buttons) {
        auto* target = workspace_->findChild<QQuickWidget*>();
        const auto button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, pos, target->mapToGlobal(pos), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(target, &event);
    }

    static QPointingDevice* TouchScreen() {
        static QPointingDevice* screen = QTest::createTouchDevice();
        return screen;
    }

    /// Touches the test's own window, as a real touch screen driver does. Given the child widget
    /// instead, Qt looks for the window at that place on the screen, so the touches are lost
    /// while another program's window is in front.
    QTest::QTouchEventSequence Touch() {
        return QTest::touchEvent(workspace_->windowHandle(), TouchScreen(), false);
    }

    QPoint InWindow(QPointF pos) const {
        return workspace_->findChild<QQuickWidget*>()->mapTo(workspace_.get(), pos).toPoint();
    }

    // Press and release follow each other without a redraw in between: on a busy machine that
    // could take long enough to count as a long press instead of a tap.
    void Tap(const QPoint& pos) {
        Touch().press(0, InWindow(pos)).commit(false);
        Touch().release(0, InWindow(pos)).commit(false);
    }

    void Click(QPointF pos) {
        Mouse(QEvent::MouseButtonPress, pos, Qt::LeftButton);
        Mouse(QEvent::MouseButtonRelease, pos, Qt::NoButton);
    }

    /// Moves every finger from its first to its second point in ten steps.
    void Swipe(const std::vector<std::pair<QPointF, QPointF>>& fingers) {
        auto* target = workspace_->findChild<QQuickWidget*>();
        constexpr int kSteps = 10;
        for (int step = 0; step <= kSteps + 1; ++step) {
            auto touch = Touch();
            for (std::size_t i = 0; i < fingers.size(); ++i) {
                const auto& [from, to] = fingers[i];
                const QPoint pos = InWindow(from + (to - from) * std::min(step, kSteps) / kSteps);
                const int id = static_cast<int>(i);
                if (step == 0) {
                    touch.press(id, pos);
                } else if (step > kSteps) {
                    touch.release(id, pos);
                } else {
                    touch.move(id, pos);
                }
            }
            touch.commit(false);
            // Qt merges the moves between two frames into one. A machine too slow to draw in
            // between would turn the whole gesture into a single jump, so draw after each step.
            target->grabFramebuffer();
        }
        // Draw once more so the last step reaches the camera, then deliver its report.
        target->grabFramebuffer();
        QApplication::processEvents();
    }

    std::string TopFace() const {
        for (const auto& face : session_.ListFaces("body_1")) {
            if (face.info.normal.z > 0.9) {
                return face.id;
            }
        }
        return {};
    }

    double CameraDistance() const {
        const auto cam = shared_->CaptureCameraState();
        return std::hypot(
            cam.position[0] - cam.focalPoint[0],
            cam.position[1] - cam.focalPoint[1],
            cam.position[2] - cam.focalPoint[2]);
    }

    document::DocumentSession session_;
    std::unique_ptr<TabletWorkspace> workspace_;
    viewport::ViewportWidget* shared_ = nullptr; // Owned by workspace_
};

TEST_F(TabletViewportTest, DrawsTheDocument) {
    QApplication::processEvents();
    ASSERT_FALSE(ShowsModel());
    SyncAll();
    EXPECT_TRUE(WaitFor([this]() { return ShowsModel(); }));
    EXPECT_FALSE(shared_->isVisible());
}

TEST_F(TabletViewportTest, TapSelectsAFaceAndPushPullUsesIt) {
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));

    Click({400.0, 260.0});
    ASSERT_TRUE(WaitFor([this]() { return workspace_->Bridge()->SelectionKindString() == "face"; }));
    EXPECT_EQ(shared_->CurrentSelection().bodyId, "body_1");

    const double before = session_.GetBodyVolume("body_1").value;
    workspace_->Bridge()->setEditValue(5.0);
    workspace_->Bridge()->finishEdit();
    EXPECT_GT(session_.GetBodyVolume("body_1").value, before + 1.0);

    Click({400.0, 590.0});
    EXPECT_TRUE(WaitFor([this]() { return workspace_->Bridge()->SelectionKindString() == "none"; }));
}

TEST_F(TabletViewportTest, SelectedFaceIsTintedAndTheRestStays) {
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));
    auto* view = workspace_->findChild<QQuickWidget*>();
    const QImage before = view->grabFramebuffer();
    const QPoint center = before.rect().center();
    const QPoint background(before.width() / 2, 4);

    Click(QPointF(view->width() / 2.0, view->height() / 2.0));
    ASSERT_TRUE(WaitFor([this]() { return workspace_->Bridge()->SelectionKindString() == "face"; }));
    EXPECT_TRUE(WaitFor([&]() { return view->grabFramebuffer().pixel(center) != before.pixel(center); }));
    const QImage after = view->grabFramebuffer();
    EXPECT_EQ(after.pixel(background), before.pixel(background));
    // The highlight is see-through, so the face stays bright under it.
    EXPECT_GT(qBlue(after.pixel(center)), 100);
}

TEST_F(TabletViewportTest, NoChoiceOfLookTurnsTheModelBlack) {
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));
    auto* view = workspace_->findChild<QQuickWidget*>();
    const auto middle = [view]() {
        const QImage image = view->grabFramebuffer();
        return image.pixel(image.rect().center());
    };
    QRgb before = middle();
    const auto isBrightAfterChange = [&](const char* what) {
        EXPECT_TRUE(WaitFor([&]() { return middle() != before; })) << what;
        before = middle();
        EXPECT_GT(qGray(before), 90) << what;
    };
    // Metal first, before any light was chosen
    workspace_->Bridge()->applyAppearance(QStringLiteral("anodized_aluminum"));
    isBrightAfterChange("aluminum");
    workspace_->Bridge()->applyLighting(QStringLiteral("warm"));
    isBrightAfterChange("warm light");
    workspace_->Bridge()->applyLighting(QStringLiteral("lab"));
    isBrightAfterChange("lab light");
    workspace_->Bridge()->applyAppearance(QStringLiteral("gold"));
    isBrightAfterChange("gold");
    workspace_->Bridge()->applyAppearance(QStringLiteral("default"));
    isBrightAfterChange("plain");
}

TEST_F(TabletViewportTest, TapsCollectFacesAndASectionOpensTheModel) {
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));
    auto* bridge = workspace_->Bridge();

    Click({400.0, 220.0});
    ASSERT_TRUE(WaitFor([&]() { return shared_->SelectedItems().size() == 1; }));
    Click({330.0, 370.0});
    ASSERT_TRUE(WaitFor([&]() { return shared_->SelectedItems().size() == 2; }));
    EXPECT_EQ(bridge->SelectionKindString(), "face");
    Click({400.0, 590.0});
    ASSERT_TRUE(WaitFor([&]() { return bridge->SelectionKindString() == "none"; }));

    auto* view = workspace_->findChild<QQuickWidget*>();
    bridge->toggleSection();
    bridge->setSectionBase(QStringLiteral("top"));
    QApplication::processEvents();
    view->grabFramebuffer();
    // The upper half is gone from the picture, so a tap there finds nothing or something lower.
    Click({400.0, 220.0});
    EXPECT_FALSE(WaitFor([&]() {
        return !shared_->SelectedItems().empty() && shared_->SelectedItems().front().subId == TopFace();
    },
                         500));
    bridge->toggleSection();
    Click({400.0, 590.0});
    QApplication::processEvents();
    Click({400.0, 220.0});
    EXPECT_TRUE(WaitFor([&]() {
        return !shared_->SelectedItems().empty() && shared_->SelectedItems().front().subId == TopFace();
    }));
}

TEST_F(TabletViewportTest, DoubleTapWhereTheArrowAppearsSelectsTheBody) {
    // The second tap comes only after the picture was shown. The graphics driver can hold that up
    // for more than a second, seen while the screen was locked and off, which is longer than a
    // double tap may take. This test is about what the taps do, so it gives them more time. That
    // the app's own work does not count is tested in tablet_controls_tests.cpp.
    const auto oldInterval = qScopeGuard([before = QApplication::doubleClickInterval()]() { QApplication::setDoubleClickInterval(before); });
    QApplication::setDoubleClickInterval(3000);
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));
    auto* bridge = workspace_->Bridge();
    const auto keypadIsOpen = [this]() {
        const auto* keypad = workspace_->findChild<QQuickWidget*>()->rootObject()->findChild<QQuickItem*>("keypad");
        return keypad && keypad->isVisible();
    };
    const auto arrow = [&]() {
        const auto handle = bridge->Handles().value(0).toMap();
        return QPointF(handle.value("x").toDouble(), handle.value("y").toDouble());
    };
    Click({400.0, 220.0});
    ASSERT_TRUE(WaitFor([&]() { return bridge->SelectionKindString() == "face"; }));
    const QPointF middle = arrow();
    const auto startAgain = [&]() {
        bridge->finishEdit();
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100);
    };

    for (const bool finger : {true, false}) {
        startAgain();
        const auto tap = [&]() { finger ? Tap(middle.toPoint()) : Click(middle); };
        tap();
        ASSERT_TRUE(WaitFor([&]() { return bridge->SelectionKindString() == "face"; })) << finger;
        tap();
        EXPECT_TRUE(WaitFor([&]() { return bridge->SelectionKindString() == "body"; })) << finger;
        EXPECT_FALSE(keypadIsOpen()) << finger;
    }

    // A tap that comes later is meant for the arrow.
    startAgain();
    Tap(middle.toPoint());
    ASSERT_TRUE(WaitFor([&]() { return bridge->SelectionKindString() == "face"; }));
    QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100);
    Tap(middle.toPoint());
    EXPECT_TRUE(WaitFor(keypadIsOpen));
    EXPECT_EQ(bridge->SelectionKindString(), "face");
}

TEST_F(TabletViewportTest, DragOrbitsWithoutSelectingAndSharesTheCamera) {
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));
    const auto before = shared_->CaptureCameraState();

    Mouse(QEvent::MouseButtonPress, {400.0, 300.0}, Qt::LeftButton);
    for (int i = 1; i <= 10; ++i) {
        Mouse(QEvent::MouseMove, {400.0 + 12.0 * i, 300.0}, Qt::LeftButton);
        QApplication::processEvents();
    }
    Mouse(QEvent::MouseButtonRelease, {520.0, 300.0}, Qt::NoButton);

    EXPECT_TRUE(WaitFor([&]() {
        return std::abs(shared_->CaptureCameraState().position[0] - before.position[0]) > 1.0;
    }));
    EXPECT_EQ(workspace_->Bridge()->SelectionKindString(), "none");
}

TEST_F(TabletViewportTest, AFingerMovesASelectedPartOfAnExplodedView) {
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));
    // The desktop does this for the Exploded View command.
    shared_->SetExplodedView({{"body_1", {{0.0, 0.0, 5.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}}});
    viewport::SelectionInfo body;
    body.kind = viewport::SelectionKind::Body;
    body.bodyId = "body_1";
    shared_->SetSelection(body);
    ASSERT_TRUE(WaitFor([this]() { return workspace_->Bridge()->SelectionKindString() == "body"; }));
    EXPECT_TRUE(workspace_->Bridge()->Handles().isEmpty());

    std::vector<std::string> dragged;
    int moves = 0;
    int drops = 0;
    QObject::connect(shared_, &viewport::ViewportWidget::BodyDragStarted, shared_,
                     [&](const std::string& id, const kernel::Vec3&) { dragged.push_back(id); });
    QObject::connect(shared_, &viewport::ViewportWidget::BodyDragged, shared_, [&]() { ++moves; });
    QObject::connect(shared_, &viewport::ViewportWidget::BodyDragFinished, shared_, [&]() { ++drops; });
    workspace_->findChild<QQuickWidget*>()->grabFramebuffer();
    QApplication::processEvents();
    const auto camera = shared_->CaptureCameraState();
    Swipe({{{400.0, 300.0}, {460.0, 300.0}}});
    EXPECT_TRUE(WaitFor([&]() { return drops == 1; }));
    EXPECT_EQ(dragged, std::vector<std::string>{"body_1"});
    EXPECT_GT(moves, 0);
    EXPECT_EQ(shared_->CaptureCameraState().position, camera.position) << "the view stays";
}

TEST_F(TabletViewportTest, FingersTapOrbitZoomAndPan) {
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));

    Tap({400, 260});
    EXPECT_TRUE(WaitFor([this]() { return workspace_->Bridge()->SelectionKindString() == "face"; }));

    const auto before = shared_->CaptureCameraState();
    const double distance = CameraDistance();
    Swipe({{{400.0, 300.0}, {520.0, 300.0}}});
    EXPECT_TRUE(WaitFor([&]() {
        return std::abs(shared_->CaptureCameraState().position[0] - before.position[0]) > 1.0;
    }));
    EXPECT_NEAR(CameraDistance(), distance, 1.0e-3);

    Swipe({{{350.0, 300.0}, {250.0, 300.0}}, {{450.0, 300.0}, {550.0, 300.0}}});
    EXPECT_TRUE(WaitFor([&]() { return CameraDistance() < distance * 0.7; }));

    const auto zoomed = shared_->CaptureCameraState();
    const double zoomedDistance = CameraDistance();
    Swipe({{{350.0, 300.0}, {350.0, 400.0}}, {{450.0, 300.0}, {450.0, 400.0}}});
    EXPECT_TRUE(WaitFor([&]() {
        return shared_->CaptureCameraState().focalPoint[2] > zoomed.focalPoint[2] + 1.0;
    }));
    EXPECT_NEAR(CameraDistance(), zoomedDistance, zoomedDistance * 0.01);
}

TEST_F(TabletViewportTest, FingersThatLandOneAfterTheOtherZoom) {
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));
    auto* view = workspace_->findChild<QQuickWidget*>();
    // Real fingers never touch at the same moment, and a pinch can start with them side by side.
    for (const double gap : {100.0, 20.0, 4.0}) {
        for (const bool together : {true, false}) {
            for (const bool alternate : {false, true}) {
                const double distance = CameraDistance();
                const auto at = [&](int step, int side) {
                    return InWindow({400.0 + side * (gap / 2.0 + step * 10.0), 300.0});
                };
                auto touch = Touch(); // Remembers where a resting finger is
                if (together) {
                    touch.press(0, at(0, -1)).press(1, at(0, 1)).commit(false);
                } else {
                    touch.press(0, at(0, -1)).commit(false);
                    view->grabFramebuffer();
                    touch.stationary(0).press(1, at(0, 1)).commit(false);
                }
                view->grabFramebuffer();
                for (int step = 1; step <= 10; ++step) {
                    if (alternate) {
                        touch.move(0, at(step, -1)).stationary(1).commit(false);
                        view->grabFramebuffer();
                        touch.stationary(0).move(1, at(step, 1)).commit(false);
                    } else {
                        touch.move(0, at(step, -1)).move(1, at(step, 1)).commit(false);
                    }
                    view->grabFramebuffer();
                }
                touch.release(0, at(10, -1)).release(1, at(10, 1)).commit(false);
                view->grabFramebuffer();
                EXPECT_TRUE(WaitFor([&]() { return CameraDistance() < distance * 0.9; }, 1000))
                    << "gap " << gap << (together ? ", together" : ", one by one") << (alternate ? ", alternating" : "");
                shared_->FitAll();
                SyncAll();
            }
        }
    }
}

TEST_F(TabletViewportTest, FollowsATurnOfTheSharedView) {
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));
    const auto top = viewport::FacingCamera(shared_->CaptureCameraState(), {50, 30, 20}, {0, 0, 1}, {0, 1, 0});
    const auto picture = [this]() { return workspace_->findChild<QQuickWidget*>()->grabFramebuffer(); };
    const QImage before = picture();
    shared_->TurnTo(top, false);
    EXPECT_TRUE(WaitFor([&]() { return picture() != before; }));
    QApplication::processEvents();
    EXPECT_GT(viewport::DirectionToCamera(shared_->CaptureCameraState()).z, 0.999);
}

TEST_F(TabletViewportTest, ANewCameraIsKeptWhileTheDocumentIsDrawn) {
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));
    auto far = shared_->CaptureCameraState(); // As for a building
    for (auto& value : far.position) {
        value *= 200.0;
    }
    shared_->RestoreCameraState(far);
    static_cast<void>(ShowsModel()); // Draws
    QApplication::processEvents();
    // As New Part does it: the empty document and then the camera for it, before anything is drawn
    session_.Reset();
    SyncAll();
    shared_->SetStandardView(viewport::StandardView::Isometric);
    const auto wanted = shared_->CaptureCameraState();
    for (int i = 0; i < 5; ++i) {
        static_cast<void>(ShowsModel());
        QApplication::processEvents();
    }
    const auto now = shared_->CaptureCameraState();
    EXPECT_NEAR(now.position[0], wanted.position[0], 1.0);
    EXPECT_NEAR(now.position[2], wanted.position[2], 1.0);
}

TEST_F(TabletViewportTest, WhatIsDrawnAfterTheCameraWasSetIsNotCutOff) {
    session_.Reset();
    SyncAll();
    auto* view = workspace_->QuickViewport();
    // As New Building does while nothing is drawn yet
    viewport::CameraState camera;
    camera.position = {0.0, -40000.0, 2000.0}; // Above the grid, which is only a dark line from the side
    camera.focalPoint = {0.0, 0.0, 2000.0};
    view->RestoreCameraState(camera);
    for (int i = 0; i < 5; ++i) {
        ASSERT_FALSE(ShowsModel());
        QApplication::processEvents();
    }
    viewport::ColoredPart wall;
    wall.id = "wall";
    wall.color = {60, 60, 60};
    wall.points = {{-6000.0F, -10000.0F, -5000.0F}, {6000.0F, -10000.0F, -5000.0F}, {6000.0F, -10000.0F, 5000.0F}, {-6000.0F, -10000.0F, 5000.0F}};
    wall.triangles = {{0, 1, 2}, {0, 2, 3}};
    const viewport::ColoredPartList parts{std::make_shared<const viewport::ColoredPart>(std::move(wall))};
    view->SetColoredParts({std::make_shared<const viewport::ColoredPartList>(parts), {}});
    EXPECT_TRUE(WaitFor([this]() { return ShowsModel(); }, 3000));
}

TEST_F(TabletViewportTest, TheSectionOfACommandCutsTheModel) {
    SyncAll();
    ASSERT_TRUE(WaitFor([this]() { return ShowsModel(); }));
    const auto picture = [this]() { return workspace_->findChild<QQuickWidget*>()->grabFramebuffer(); };
    const QImage whole = picture();
    shared_->SetSection(kernel::Plane3{{0.0, 0.0, 5.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}); // As Plan View of a building does
    EXPECT_TRUE(WaitFor([&]() { return picture() != whole; }));
    shared_->SetSection(std::nullopt);
    EXPECT_TRUE(WaitFor([&]() { return picture() == whole; }));
}

TEST_F(TabletViewportTest, AnEmptyDocumentShowsItsGrid) {
    session_.Reset();
    SyncAll();
    // Whether there is anything but the plain paper, on a line from the top to the bottom
    const auto showsGrid = [this]() {
        const QImage image = workspace_->findChild<QQuickWidget*>()->grabFramebuffer();
        int lowest = 255;
        int highest = 0;
        for (int y = image.height() * 2 / 5; y < image.height() * 3 / 5; ++y) {
            const int gray = qGray(image.pixel(image.width() * 2 / 5, y));
            lowest = std::min(lowest, gray);
            highest = std::max(highest, gray);
        }
        return highest - lowest > 8;
    };
    for (const double distance : {40000.0, 300.0, 40000.0, 300.0}) { // A new building, and a new part after it
        viewport::CameraState camera;
        camera.position = {0.5 * distance, -0.5 * distance, 0.7 * distance};
        camera.viewUp = {0.0, 0.0, 1.0};
        camera.parallelScale = 0.27 * distance;
        workspace_->QuickViewport()->RestoreCameraState(camera);
        EXPECT_TRUE(WaitFor(showsGrid, 3000)) << distance;
        for (int i = 0; i < 3; ++i) {
            static_cast<void>(showsGrid());
            QApplication::processEvents();
        }
        EXPECT_TRUE(showsGrid()) << distance;
    }
}

} // namespace

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    if (GTEST_FLAG_GET(list_tests)) {
        return RUN_ALL_TESTS(); // CTest lists the tests at build time, where there may be no display
    }
#if defined(__linux__)
    if (!qEnvironmentVariableIsSet("DISPLAY") && !qEnvironmentVariableIsSet("WAYLAND_DISPLAY") &&
        !qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
#endif
    QQuickVTKItem::setGraphicsApi();
    QApplication app(argc, argv);
    return spark3d::kernel::EndProgram(RUN_ALL_TESTS());
}
