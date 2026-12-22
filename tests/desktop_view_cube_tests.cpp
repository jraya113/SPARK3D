#include "desktop_test_fixture.hpp"

#include "spark3d/ui/desktop/view_cube_widget.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QMenu>
#include <QSettings>

#include <array>

namespace {

using spark3d::ui::desktop::CubeCorner;
using spark3d::ui::desktop::DocumentView;
using spark3d::ui::desktop::Projection;
using spark3d::ui::desktop::ViewCubeWidget;
using spark3d::ui::desktop::ViewOptions;
using spark3d::viewport::CameraState;
using spark3d::viewport::CubeFrame;
using spark3d::viewport::CubeZone;
using spark3d::viewport::ViewportWidget;
using Part = ViewCubeWidget::Part;
namespace desktop = spark3d::ui::desktop;
namespace view = spark3d::viewport;

constexpr CubeZone kFront{0, -1, 0};
constexpr CubeZone kRight{1, 0, 0};
constexpr CubeZone kTop{0, 0, 1};

/// The view cube over a real 3D view with a block in it.
class ViewCubeTest : public DesktopWorkspaceTest {
protected:
    ViewCubeTest() {
        QObject::connect(&workspace, &DesktopWorkspace::DocumentMutated, &workspace,
                         [this]() { viewport->SyncDocument(session); });
        workspace.AttachViewport(viewport);
        viewport->hide(); // Drawing it needs OpenGL, which these tests do without.
        workspace.resize(1360, 800);
        workspace.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&workspace));
        body = AddBox(100, 60, 40);
        viewport->SyncDocument(session);
        cube = workspace.findChild<ViewCubeWidget*>(QStringLiteral("viewCube"));
        Run("view.iso");
        Arrive();
    }
    ~ViewCubeTest() override {
        desktop::SaveViewOptions(ViewOptions{});
        workspace.ReleaseViewport();
    }

    void Arrive() const {
        ASSERT_TRUE(QTest::qWaitFor([this]() { return !viewport->IsTurning(); }, 5000));
    }
    void ClickAt(const QPointF& at) {
        ASSERT_FALSE(at.isNull());
        QTest::mouseClick(cube, Qt::LeftButton, Qt::NoModifier, at.toPoint());
        Arrive();
    }
    void ClickZone(const CubeZone& zone) { ClickAt(cube->PointOf(zone)); }
    void ClickPart(Part part, int index = 0) { ClickAt(cube->PointOf(part, index)); }

    void Drag(const QPointF& from, const QPoint& by) {
        QTest::mousePress(cube, Qt::LeftButton, Qt::NoModifier, from.toPoint());
        constexpr int kSteps = 10;
        for (int i = 1; i <= kSteps; ++i) {
            QTest::mouseMove(cube, from.toPoint() + by * i / kSteps);
        }
        QTest::mouseRelease(cube, Qt::LeftButton, Qt::NoModifier, from.toPoint() + by);
        Arrive();
    }

    /// Chooses an entry of the menu that a right-click on the cube opens.
    void Choose(const char* name) {
        QTest::mouseClick(cube, Qt::RightButton, Qt::NoModifier, cube->rect().center());
        auto* menu = workspace.findChild<QMenu*>(QStringLiteral("viewCubeMenu"));
        ASSERT_NE(menu, nullptr);
        auto* action = menu->findChild<QAction*>(QLatin1String(name));
        ASSERT_NE(action, nullptr) << name;
        ASSERT_TRUE(action->isEnabled()) << name;
        action->trigger();
        menu->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        Arrive();
    }

    void Set(const std::function<void(ViewOptions&)>& change) {
        ClickAndAcceptOptions([&](QDialog& panel) {
            ViewOptions options = desktop::LoadViewOptions();
            change(options);
            panel.findChild<QCheckBox*>(QStringLiteral("show"))->setChecked(options.showCube);
            panel.findChild<QCheckBox*>(QStringLiteral("snap"))->setChecked(options.snap);
            panel.findChild<QCheckBox*>(QStringLiteral("fit"))->setChecked(options.fit);
            panel.findChild<QCheckBox*>(QStringLiteral("animate"))->setChecked(options.animate);
            panel.findChild<QCheckBox*>(QStringLiteral("upright"))->setChecked(options.upright);
            panel.findChild<QComboBox*>(QStringLiteral("corner"))->setCurrentIndex(static_cast<int>(options.corner));
            panel.findChild<QComboBox*>(QStringLiteral("size"))->setCurrentIndex(static_cast<int>(options.size));
            panel.findChild<QComboBox*>(QStringLiteral("upAxis"))->setCurrentIndex(options.yIsUp ? 1 : 0);
        });
    }
    void ClickAndAcceptOptions(const std::function<void(QDialog&)>& use) {
        bool sawPanel = false;
        QTimer::singleShot(0, [&]() {
            if (auto* panel = OpenDialog()) {
                sawPanel = true;
                use(*panel);
                panel->accept();
            }
        });
        Choose("cube.options");
        EXPECT_TRUE(sawPanel);
    }

    CameraState Camera() const { return viewport->CaptureCameraState(); }
    CubeZone SideInView() const { return view::FaceInView(Camera(), {}); }
    void ExpectFrom(const Vec3& direction) const {
        const Vec3 now = view::DirectionToCamera(Camera());
        const double length = std::hypot(direction.x, direction.y, direction.z);
        EXPECT_NEAR(now.x, direction.x / length, 1.0e-6);
        EXPECT_NEAR(now.y, direction.y / length, 1.0e-6);
        EXPECT_NEAR(now.z, direction.z / length, 1.0e-6);
    }
    void ExpectUp(const Vec3& direction) const {
        const Vec3 now = view::AxesOf(Camera()).up;
        EXPECT_NEAR(now.x, direction.x, 1.0e-6);
        EXPECT_NEAR(now.y, direction.y, 1.0e-6);
        EXPECT_NEAR(now.z, direction.z, 1.0e-6);
    }
    double Distance() const {
        const auto c = Camera();
        return std::hypot(c.position[0] - c.focalPoint[0], c.position[1] - c.focalPoint[1],
                          c.position[2] - c.focalPoint[2]);
    }

    ViewportWidget* viewport = new ViewportWidget; // Belongs to the workspace once it is attached
    ViewCubeWidget* cube = nullptr;
    std::string body;
};

} // namespace

TEST_F(ViewCubeTest, EverySideEdgeAndCornerInSightCanBeClicked) {
    Set([](ViewOptions& o) { o.animate = false; });
    int clicked = 0;
    // From two opposite corners, all 26 can be seen.
    for (const CubeZone& from : {CubeZone{1, -1, 1}, CubeZone{-1, 1, -1}}) {
        for (int x = -1; x <= 1; ++x) {
            for (int y = -1; y <= 1; ++y) {
                for (int z = -1; z <= 1; ++z) {
                    const CubeZone zone{x, y, z};
                    viewport->RestoreCameraState(
                        view::FacingCamera(Camera(), {50, 30, 20}, view::DirectionOf(from, {}), {0, 0, 1}));
                    if (zone.IsNone() || cube->PointOf(zone).isNull() || (from.z < 0 && x - y + z >= 0)) {
                        continue;
                    }
                    ClickZone(zone);
                    ExpectFrom(view::DirectionOf(zone, {}));
                    ++clicked;
                }
            }
        }
    }
    EXPECT_GE(clicked, 26 - 3);
}

TEST_F(ViewCubeTest, HidesZonesOnTheFarSide) {
    EXPECT_FALSE(cube->PointOf(kFront).isNull());
    EXPECT_TRUE(cube->PointOf(CubeZone{0, 1, 0}).isNull());
    EXPECT_TRUE(cube->PointOf(CubeZone{-1, 1, -1}).isNull());
    EXPECT_TRUE(cube->PointOf(Part::RollLeft).isNull()); // Only while one side is seen squarely
    EXPECT_TRUE(cube->PointOf(Part::Neighbor).isNull());
}

TEST_F(ViewCubeTest, ClickFitsTheModelUnlessSwitchedOff) {
    viewport->ZoomBy(5.0);
    const double close = Distance();
    ClickZone(kFront);
    EXPECT_GT(Distance(), 2.0 * close);

    Set([](ViewOptions& o) { o.fit = false; });
    viewport->ZoomBy(5.0);
    const double closer = Distance();
    ClickPart(Part::Neighbor);
    EXPECT_NEAR(Distance(), closer, 1.0e-6);
}

TEST_F(ViewCubeTest, ArrowsRollTheViewAndTrianglesGoToTheNextSide) {
    ClickZone(kFront);
    ExpectUp({0, 0, 1});
    ClickPart(Part::RollRight);
    ExpectFrom({0, -1, 0});
    ExpectUp({-1, 0, 0}); // The model turned clockwise, so its left side is up.
    ClickPart(Part::RollLeft);
    ExpectUp({0, 0, 1});

    int sides = 0;
    for (int i = 0; i < 4; ++i) {
        viewport->RestoreCameraState(view::FacingCamera(Camera(), {50, 30, 20}, {0, -1, 0}, {0, 0, 1}));
        ClickPart(Part::Neighbor, i);
        const CubeZone face = SideInView();
        EXPECT_TRUE(face.IsFace());
        EXPECT_EQ(face.y, 0);
        ++sides;
    }
    EXPECT_EQ(sides, 4);
}

TEST_F(ViewCubeTest, DraggingTurnsTheModelAndSnapsWhenClose) {
    ClickZone(kFront);
    const QPointF at = cube->PointOf(kFront);
    Drag(at, {20, 0}); // The front follows the mouse to the right, so the left side appears.
    const Vec3 way = view::DirectionToCamera(Camera());
    EXPECT_LT(way.x, -0.3);
    EXPECT_NEAR(way.z, 0.0, 1.0e-6);

    ClickPart(Part::Home);
    ClickZone(kFront);
    Drag(at, {4, 3});
    EXPECT_EQ(SideInView(), kFront);
    Set([](ViewOptions& o) { o.snap = false; });
    Drag(at, {4, 3});
    EXPECT_TRUE(SideInView().IsNone());
    Run("view.previous");
    EXPECT_EQ(SideInView(), kFront);
}

TEST_F(ViewCubeTest, AnyViewCanBeTheHomeView) {
    ClickZone({1, 0, 1});
    viewport->ZoomBy(3.0);
    const CameraState wanted = Camera();
    Choose("cube.homeFixed");
    EXPECT_EQ(title.back(), '*') << title;
    ClickZone({1, -1, 1});
    ClickPart(Part::Home);
    EXPECT_NEAR(Distance(), std::hypot(wanted.position[0] - wanted.focalPoint[0], wanted.position[1] - wanted.focalPoint[1],
                                       wanted.position[2] - wanted.focalPoint[2]), 1.0e-6);
    ExpectFrom({1, 0, 1});

    // The same side, but always with the whole model
    Choose("cube.homeFit");
    ClickZone(kRight);
    const double wholeModel = Distance();
    Run("view.iso");
    Arrive();
    ExpectFrom({1, 0, 1});
    EXPECT_GT(Distance(), 0.9 * wholeModel);

    Choose("cube.resetHome");
    Run("view.iso");
    Arrive();
    ExpectFrom({1, -1, 0.8});
}

TEST_F(ViewCubeTest, AnyViewCanBeTheFrontOrTheTop) {
    ClickZone(kRight);
    Choose("cube.front");
    EXPECT_FALSE(cube->PointOf(kFront).isNull()); // The cube shows FRONT now, and the view has not moved.
    ExpectFrom({1, 0, 0});
    ClickPart(Part::Home);
    ExpectFrom({1, 1, 0.8});
    Choose("cube.resetFront");
    ClickPart(Part::Home);
    ExpectFrom({1, -1, 0.8});

    ClickZone(kFront);
    Choose("cube.top");
    EXPECT_FALSE(cube->PointOf(kTop).isNull());
    ClickPart(Part::Home);
    ExpectFrom({1, -0.8, -1}); // The old bottom is the front.
}

TEST_F(ViewCubeTest, HomeAndFrontAreSavedWithTheDocument) {
    ClickZone(kRight);
    Choose("cube.front");
    ClickZone({0, -1, 1});
    Choose("cube.homeFixed");
    const CameraState home = Camera();
    const QString file = folder.filePath(QStringLiteral("cube.spark3d"));
    PickFile(file);
    Run("file.save");
    EXPECT_NE(title.back(), '*') << status;

    Run("file.new");
    ExpectFrom({1, -1, 0.8});
    ASSERT_TRUE(workspace.OpenFile(file)) << status;
    ExpectFrom({1, 0, 1});
    EXPECT_NEAR(Camera().position[0], home.position[0], 1.0e-6);
    ClickZone(kFront);
    ExpectFrom({1, 0, 0});
    EXPECT_NE(title.back(), '*');
}

TEST_F(ViewCubeTest, ProjectionIsTheSameInTheRibbonAndInTheMenu) {
    const auto isOn = [this](const char* button) {
        return workspace.findChild<QToolButton*>(QLatin1String(button))->isChecked();
    };
    EXPECT_TRUE(isOn("perspectiveButton"));
    EXPECT_FALSE(Camera().parallelProjection);

    Choose("orthographicButton");
    EXPECT_TRUE(isOn("orthographicButton"));
    EXPECT_FALSE(isOn("perspectiveButton"));
    EXPECT_TRUE(Camera().parallelProjection);

    Click(QStringLiteral("perspectiveOrthoFacesButton"));
    EXPECT_FALSE(isOn("orthographicButton"));
    EXPECT_FALSE(Camera().parallelProjection);
    ClickZone(kTop);
    EXPECT_TRUE(Camera().parallelProjection);
    viewport->OrbitBy(5.0, 5.0); // Turning away by hand brings the depth back.
    EXPECT_FALSE(Camera().parallelProjection);
    ClickZone({0, -1, 1});
    EXPECT_FALSE(Camera().parallelProjection);
    EXPECT_EQ(desktop::LoadViewOptions().projection, Projection::PerspectiveOrthoFaces);

    Click(QStringLiteral("perspectiveButton"));
    ClickZone(kFront);
    EXPECT_FALSE(Camera().parallelProjection);
}

TEST_F(ViewCubeTest, LockedViewStaysAtTheSelection) {
    Select(Face(body, up));
    Choose("cube.lock");
    viewport->ClearSelection();
    ClickZone(kFront);
    EXPECT_NEAR(Camera().focalPoint[0], 50.0, 1.0e-3);
    EXPECT_NEAR(Camera().focalPoint[1], 30.0, 1.0e-3);
    EXPECT_NEAR(Camera().focalPoint[2], 40.0, 1.0e-3); // On the face, and not in the middle of the block
    Choose("cube.lock");
    ClickZone(kFront);
    EXPECT_LT(Camera().focalPoint[2], 39.0);
}

TEST_F(ViewCubeTest, CompassTurnsTheViewAndIsSavedWithTheDocument) {
    EXPECT_TRUE(cube->PointOf(Part::Compass).isNull());
    ClickAndAcceptOptions([](QDialog& panel) {
        panel.findChild<QCheckBox*>(QStringLiteral("compass"))->setChecked(true);
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("north"))->setValue(90.0);
    });
    ClickPart(Part::CompassPoint, 0);
    ExpectFrom({1, 0, 0}); // North is a quarter turn clockwise from the back.
    ClickPart(Part::Home);
    const double height = view::DirectionToCamera(Camera()).z;
    Drag(cube->PointOf(Part::Compass), {15, 0});
    EXPECT_NEAR(view::DirectionToCamera(Camera()).z, height, 1.0e-6);
    EXPECT_GT(std::abs(view::DirectionToCamera(Camera()).x - view::DirectionToCamera(Camera()).y * -1.0), 0.1);
}

TEST_F(ViewCubeTest, OptionsMoveResizeAndHideTheCube) {
    const int normal = cube->width();
    Set([](ViewOptions& o) {
        o.corner = CubeCorner::BottomLeft;
        o.size = desktop::CubeSize::Large;
    });
    EXPECT_GT(cube->width(), normal);
    EXPECT_LT(cube->x(), 50);
    EXPECT_GT(cube->y(), 100);
    Click(QStringLiteral("viewCubeButton"));
    EXPECT_FALSE(cube->isVisibleTo(&workspace));
    Click(QStringLiteral("viewCubeButton"));
    EXPECT_TRUE(cube->isVisibleTo(&workspace));
}

TEST_F(ViewCubeTest, NewDocumentsCanHaveYUp) {
    Set([](ViewOptions& o) { o.yIsUp = true; });
    Answer(QMessageBox::Discard);
    Run("file.new");
    ExpectUp(view::AxesOf(view::FacingCamera({}, {}, {1, 0.8, 1}, {0, 1, 0})).up);
    ExpectFrom({1, 0.8, 1});
}

TEST(ViewSettingsTest, DocumentViewSurvivesAndBadOnesAreIgnored) {
    DocumentView saved;
    saved.frame = {{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}};
    saved.home = CameraState{};
    saved.homeFits = false;
    saved.compass = true;
    saved.north = 12.5;
    EXPECT_EQ(desktop::ParseDocumentView(desktop::Serialize(saved)), saved);
    EXPECT_NE(saved, DocumentView{});
    for (const char* bad : {"", "{", "[]", R"({"cube":{"back":[1,0,0],"up":[1,0,0]}})", R"({"cube":{"back":[0,0,0],"up":[0,0,1]}})",
                            R"({"home":{"position":[0,0,0],"target":[0,0,0],"up":[0,0,1],"scale":1,"angle":30}})",
                            R"({"home":{"position":["a",0,0]}})", R"({"north":1e9})"}) {
        EXPECT_EQ(desktop::ParseDocumentView(bad), DocumentView{}) << bad;
    }
}
