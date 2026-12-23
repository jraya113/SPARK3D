#include "desktop_test_fixture.hpp"

#include "drawing_canvas.hpp"
#include "spacemouse_settings.hpp"

#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QWheelEvent>

namespace {

using spark3d::ui::desktop::LoadSpaceMouseConfig;
using spark3d::ui::desktop::SaveSpaceMouseConfig;
using spark3d::ui::desktop::SpaceMouseConfig;
using spark3d::ui::desktop::SpaceMouseController;
using spark3d::ui::desktop::SpaceMouseNavigationMode;
using spark3d::ui::desktop::SpaceMousePacket;
using spark3d::ui::desktop::SpaceMouseZoom;
using spark3d::viewport::CameraState;
using spark3d::viewport::ViewportWidget;
namespace view = spark3d::viewport;

/// A 3D mouse over a real 3D view with a block in it.
class DesktopSpaceMouseTest : public DesktopWorkspaceTest {
protected:
    DesktopSpaceMouseTest() {
        QObject::connect(&workspace, &DesktopWorkspace::DocumentMutated, &workspace,
                         [this]() { viewport->SyncDocument(session); });
        workspace.AttachViewport(viewport);
        viewport->hide(); // Drawing it needs OpenGL, which these tests do without.
        workspace.resize(1360, 800);
        workspace.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&workspace));
        AddBox(100, 60, 40);
        viewport->SyncDocument(session);
        viewport->SetStandardView(view::StandardView::Front);
        viewport->FitAll();
    }
    ~DesktopSpaceMouseTest() override {
        SaveSpaceMouseConfig(SpaceMouseConfig::Default());
        workspace.ReleaseViewport();
    }

    /// Holds the cap like this for a short time, then lets it go.
    void Hold(const SpaceMousePacket& packet, const std::function<void()>& during = {}) {
        for (int i = 0; i < 15; ++i) {
            workspace.OnSpaceMouseReport(packet);
            QTest::qWait(10);
        }
        if (during) {
            during();
        }
        SpaceMousePacket still;
        still.hasTranslation = still.hasRotation = true;
        workspace.OnSpaceMouseReport(still);
        QTest::qWait(30);
    }

    static SpaceMousePacket Pushed(int16_t SpaceMousePacket::*axis, int16_t value = 350) {
        SpaceMousePacket packet;
        packet.hasTranslation = packet.hasRotation = true;
        packet.*axis = value;
        return packet;
    }

    view::ScreenPoint Seen(const Vec3& point) const {
        const auto at = view::ProjectToScreen(viewport->CaptureCameraState(), 800, 800, point);
        EXPECT_TRUE(at);
        return at.value_or(view::ScreenPoint{});
    }

    ViewportWidget* viewport = new ViewportWidget(&workspace);
};

} // namespace

TEST_F(DesktopSpaceMouseTest, MovesTheModelWithTheCapAndStops) {
    const auto box = viewport->VisibleBox();
    ASSERT_TRUE(box);
    const Vec3 middle{0.5 * (box->min.x + box->max.x), 0.5 * (box->min.y + box->max.y), 0.5 * (box->min.z + box->max.z)};
    const Vec3 near{middle.x, box->min.y, middle.z};
    const auto middleBefore = Seen(middle);
    const auto nearBefore = Seen(near);
    Hold(Pushed(&SpaceMousePacket::rz)); // Clockwise from above
    EXPECT_NEAR(Seen(middle).x, middleBefore.x, 0.01);
    EXPECT_NEAR(Seen(middle).y, middleBefore.y, 0.01);
    EXPECT_LT(Seen(near).x, nearBefore.x - 5.0);
    EXPECT_NEAR(Seen(near).y, nearBefore.y, 0.01);

    const auto before = Seen(middle);
    Hold(Pushed(&SpaceMousePacket::tx));
    EXPECT_GT(Seen(middle).x, before.x + 20.0);
    EXPECT_NEAR(Seen(middle).y, before.y, 0.5);

    const CameraState after = viewport->CaptureCameraState();
    QTest::qWait(60);
    EXPECT_EQ(viewport->CaptureCameraState(), after);
    EXPECT_FALSE(workspace.findChild<QTimer*>(QStringLiteral("spaceMouseTimer"))->isActive());
}

TEST_F(DesktopSpaceMouseTest, MovesADrawingSheetInsteadOfTheModelBehindIt) {
    auto* action = workspace.findChild<QAction*>(QStringLiteral("newDrawingAction"));
    ASSERT_NE(action, nullptr);
    action->trigger();
    auto* canvas = workspace.findChild<spark3d::ui::desktop::DrawingCanvas*>();
    ASSERT_NE(canvas, nullptr);
    ASSERT_TRUE(canvas->isVisible());
    const CameraState model = viewport->CaptureCameraState();
    const QPointF from = canvas->ToScreen({0, 0});
    Hold(Pushed(&SpaceMousePacket::tx));
    EXPECT_GT(canvas->ToScreen({0, 0}).x(), from.x() + 20.0);
    const double width = canvas->ToScreen({100, 0}).x() - canvas->ToScreen({0, 0}).x();
    Hold(Pushed(&SpaceMousePacket::ty)); // Towards the user: bigger
    EXPECT_GT(canvas->ToScreen({100, 0}).x() - canvas->ToScreen({0, 0}).x(), width * 1.02);
    EXPECT_EQ(viewport->CaptureCameraState(), model);
}

TEST_F(DesktopSpaceMouseTest, IgnoresTheWheelOfTheDriverWhileTheCapIsHeld) {
    const auto wheel = [this]() {
        const QPointF at(100, 100);
        QWheelEvent event(at, viewport->mapToGlobal(at), {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(viewport, &event);
    };
    Hold(Pushed(&SpaceMousePacket::tx), [&]() {
        const CameraState before = viewport->CaptureCameraState();
        wheel();
        EXPECT_EQ(viewport->CaptureCameraState(), before);
    });
    const CameraState before = viewport->CaptureCameraState();
    wheel();
    EXPECT_NE(viewport->CaptureCameraState(), before);
}

TEST_F(DesktopSpaceMouseTest, TestWindowShowsTheDeviceAndLeavesTheViewAlone) {
    const auto dialogCalled = [](const char* name) {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        return dialog && dialog->objectName() == QLatin1String(name) ? dialog : nullptr;
    };
    bool tested = false;
    const CameraState before = viewport->CaptureCameraState();
    QTimer::singleShot(0, [&]() {
        auto* settings = dialogCalled("spaceMouseSettings");
        ASSERT_NE(settings, nullptr);
        QTimer::singleShot(0, [&]() {
            auto* window = dialogCalled("spaceMouseTest");
            ASSERT_NE(window, nullptr);
            auto* status = window->findChild<QLabel*>(QStringLiteral("spaceMouseStatus"));
            EXPECT_TRUE(status->text().contains(QStringLiteral("Move the cap")));
            const QImage part = window->findChild<QWidget*>(QStringLiteral("spaceMousePart"))->grab().toImage();
            auto* light = window->findChild<QLabel*>(QStringLiteral("spaceMouseLight1"));
            const QString off = light->styleSheet();
            Hold(Pushed(&SpaceMousePacket::rz), [&]() {
                SpaceMousePacket button;
                button.hasButtons = true;
                button.buttonMask = 2; // Shows the whole model, but not here
                workspace.OnSpaceMouseReport(button);
                QTest::qWait(40);
                EXPECT_NE(light->styleSheet(), off);
            });
            EXPECT_NE(window->findChild<QWidget*>(QStringLiteral("spaceMousePart"))->grab().toImage(), part);
            EXPECT_FALSE(status->text().contains(QStringLiteral("Move the cap")));
            tested = true;
            window->reject();
        });
        settings->findChild<QPushButton*>(QStringLiteral("spaceMouseTestButton"))->click();
        settings->reject();
    });
    Click(QStringLiteral("spaceMouseButton"));
    EXPECT_TRUE(tested);
    EXPECT_EQ(viewport->CaptureCameraState(), before);
    Hold(Pushed(&SpaceMousePacket::tx)); // Moves it again afterwards
    EXPECT_NE(viewport->CaptureCameraState(), before);
}

TEST_F(DesktopSpaceMouseTest, SettingsAreKeptAndCanBeCancelled) {
    SpaceMouseController device;
    const auto open = [&](const std::function<void(QDialog&)>& use) {
        QTimer::singleShot(0, [&use]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            use(*dialog);
        });
        return spark3d::ui::desktop::EditSpaceMouseSettings(device, &workspace);
    };
    const auto change = [](QDialog& dialog) {
        dialog.findChild<QDoubleSpinBox*>(QStringLiteral("turnSpeed"))->setValue(2.5);
        dialog.findChild<QCheckBox*>(QStringLiteral("reverseForward"))->setChecked(true);
        dialog.findChild<QComboBox*>(QStringLiteral("spaceMouseZoom"))->setCurrentIndex(1);
    };
    EXPECT_FALSE(open([&](QDialog& dialog) {
        change(dialog);
        EXPECT_DOUBLE_EQ(device.Config().rotationSpeed, 2.5); // Can be tried at once
        dialog.reject();
    }));
    EXPECT_DOUBLE_EQ(device.Config().rotationSpeed, 1.0);
    EXPECT_FALSE(LoadSpaceMouseConfig().reverseForward);

    EXPECT_TRUE(open([&](QDialog& dialog) {
        change(dialog);
        dialog.accept();
    }));
    const SpaceMouseConfig kept = LoadSpaceMouseConfig();
    EXPECT_DOUBLE_EQ(kept.rotationSpeed, 2.5);
    EXPECT_TRUE(kept.reverseForward);
    EXPECT_FALSE(kept.reverseUp);
    EXPECT_EQ(kept.zoomBy, SpaceMouseZoom::UpDown);
    EXPECT_EQ(kept.navigationMode, SpaceMouseNavigationMode::ObjectMode);
    EXPECT_FALSE(kept.buttonBindings.empty());
}
