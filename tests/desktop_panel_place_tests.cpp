#include "desktop_test_fixture.hpp"

#include "panel_place.hpp"

#include <QDockWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QScreen>

namespace {

using spark3d::ui::desktop::PanelColumn;
using spark3d::ui::desktop::PanelPlace;
using spark3d::ui::desktop::SavedPanelPlace;
using spark3d::ui::desktop::SavePanelPlace;

/// Panels of commands beside the 3D view, and in a window of their own.
class DesktopPanelPlaceTest : public DesktopWorkspaceTest {
protected:
    DesktopPanelPlaceTest() {
        workspace.resize(1200, 760);
        workspace.move(20, 20);
        workspace.show();
        edge = session.ListEdges(AddBox(40, 40, 20)).front().id;
        QApplication::processEvents();
    }
    ~DesktopPanelPlaceTest() override { SavePanelPlace(PanelPlace::OverModel); } // For the next test

    /// The panel moves once the window has made room for it.
    static void Settle() {
        for (int i = 0; i < 5; ++i) {
            QApplication::processEvents();
        }
    }

    QRect ViewArea() const {
        const auto* view = workspace.findChild<QWidget*>(QStringLiteral("viewArea"));
        return {view->mapToGlobal(QPoint()), view->size()};
    }

    static QRect OnScreen(const QWidget& widget) { return {widget.mapToGlobal(QPoint()), widget.size()}; }

    static void Choose(QDialog& panel, const char* place) {
        auto* action = panel.findChild<QAction*>(QStringLiteral("panelPlace.") + QLatin1String(place));
        ASSERT_NE(action, nullptr);
        action->trigger();
        Settle();
    }

    /// Drags the header, as the mouse does.
    void DragHeader(QDialog& panel, const QPoint& to) {
        auto* header = panel.findChild<QWidget*>(QStringLiteral("panelHeader"));
        const QPoint from = header->mapToGlobal(QPoint(30, 8));
        const auto send = [&](QEvent::Type type, const QPoint& at, Qt::MouseButtons buttons) {
            QMouseEvent event(type, header->mapFromGlobal(at), at, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, {});
            QApplication::sendEvent(header, &event);
        };
        send(QEvent::MouseButtonPress, from, Qt::LeftButton);
        send(QEvent::MouseMove, (from + to) / 2, Qt::LeftButton);
        send(QEvent::MouseMove, to, Qt::LeftButton);
        for (const auto* top : QApplication::topLevelWidgets()) {
            if (top->objectName() == QStringLiteral("panelLanding")) {
                EXPECT_TRUE(top->isVisible());
                EXPECT_EQ(top->windowType(), Qt::ToolTip);
                EXPECT_TRUE(top->windowFlags().testFlag(Qt::FramelessWindowHint)) << "it has no title bar";
                ++framesSeen;
                landing = top->geometry();
            }
        }
        send(QEvent::MouseButtonRelease, to, Qt::NoButton);
        Settle();
    }

    std::string edge;
    int framesSeen = 0; // Of those that show where the panel lands
    QRect landing;      // The last of them
};

TEST_F(DesktopPanelPlaceTest, APanelIsDockedBesideTheViewAndStaysThere) {
    Select(edge);
    const int before = ViewArea().width();
    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        for (const auto* side : {"left", "right"}) {
            Choose(panel, side);
            EXPECT_FALSE(panel.isWindow());
            EXPECT_LT(ViewArea().width(), before - 200) << side;
            EXPECT_FALSE(OnScreen(panel).intersects(ViewArea())) << side;
            EXPECT_EQ(OnScreen(panel), OnScreen(*PanelColumn(workspace))) << side;
            EXPECT_EQ(std::string(side) == "left", OnScreen(panel).x() < ViewArea().x());
            EXPECT_EQ(OpenPanel(), &panel);
        }
        Accept(panel);
    });
    ASSERT_EQ(session.ListFeatures().size(), 2u) << Error();
    Settle();
    EXPECT_NE(PanelColumn(workspace), nullptr) << "the view keeps its size between two commands";
    const int beside = ViewArea().width();
    EXPECT_LT(beside, before - 200);
    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        Settle();
        EXPECT_EQ(OnScreen(panel), OnScreen(*PanelColumn(workspace)));
        EXPECT_EQ(ViewArea().width(), beside);
        Choose(panel, "model");
        EXPECT_TRUE(ViewArea().contains(OnScreen(panel)));
        panel.reject();
    });
    EXPECT_EQ(PanelColumn(workspace), nullptr);
    EXPECT_EQ(ViewArea().width(), before);
}

TEST_F(DesktopPanelPlaceTest, APanelInAWindowOfItsOwnStillWorks) {
    QPoint left;
    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        Choose(panel, "window");
        EXPECT_TRUE(panel.isWindow());
        EXPECT_TRUE(panel.isVisible());
        DragHeader(panel, panel.mapToGlobal(QPoint(30, 8)) + QPoint(90, 60));
        EXPECT_EQ(SavedPanelPlace(), PanelPlace::Window);
        left = panel.pos();
        Select(edge);
        Accept(panel);
    });
    ExpectAdded(FeatureType::Fillet, 2);
    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        EXPECT_TRUE(panel.isWindow());
        EXPECT_EQ(panel.pos(), left) << "the next panel opens where the last one was";
        QTest::keyClick(&panel, Qt::Key_Escape);
    });
    EXPECT_EQ(OpenPanel(), nullptr);
}

TEST_F(DesktopPanelPlaceTest, DraggingTheHeaderDocksAndUndocks) {
    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        const auto view = ViewArea();
        DragHeader(panel, view.center());
        EXPECT_EQ(SavedPanelPlace(), PanelPlace::OverModel);
        EXPECT_NEAR(panel.mapToGlobal(QPoint(30, 8)).x(), view.center().x(), 3) << "as before, it moves over the view";

        DragHeader(panel, {view.right() - 3, view.center().y()});
        EXPECT_EQ(SavedPanelPlace(), PanelPlace::Right);
        EXPECT_EQ(OnScreen(panel), OnScreen(*PanelColumn(workspace)));

        const QPoint inView(ViewArea().center().x(), ViewArea().top() + 40); // With room for the panel below it
        DragHeader(panel, inView);
        EXPECT_EQ(SavedPanelPlace(), PanelPlace::OverModel);
        EXPECT_FALSE(panel.isWindow());
        EXPECT_NEAR(panel.mapToGlobal(QPoint(30, 8)).y(), inView.y(), 3);
        EXPECT_EQ(landing.size(), panel.size()) << "the frame is not as high as the column";

        const QPoint outside = OnScreen(workspace).bottomLeft() + QPoint(100, 30);
        DragHeader(panel, outside);
        EXPECT_EQ(SavedPanelPlace(), PanelPlace::Window);
        EXPECT_TRUE(panel.isWindow());
        EXPECT_NEAR(panel.mapToGlobal(QPoint(30, 8)).y(), outside.y(), 3);
        EXPECT_EQ(landing.size(), panel.size());
        Choose(panel, "right");
        const int docked = panel.height();
        DragHeader(panel, outside);
        EXPECT_TRUE(panel.isWindow());
        EXPECT_EQ(landing.size(), panel.size()) << "docked it was " << docked << " high";

        DragHeader(panel, {ViewArea().left() + 3, ViewArea().center().y()});
        EXPECT_EQ(SavedPanelPlace(), PanelPlace::Left);
        EXPECT_FALSE(panel.isWindow());
        panel.reject();
    });
    EXPECT_GT(framesSeen, 0);
    for (auto* top : QApplication::topLevelWidgets()) {
        EXPECT_NE(top->objectName(), QStringLiteral("panelLanding")) << "the frame is gone";
    }
}

TEST_F(DesktopPanelPlaceTest, AnUndockedPanelIsWholeInSight) {
    workspace.move(0, 0);
    workspace.resize(1000, 600);
    Settle();
    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        Choose(panel, "right");
        const int docked = panel.height();
        DragHeader(panel, {ViewArea().center().x(), ViewArea().bottom() - 5});
        ASSERT_EQ(SavedPanelPlace(), PanelPlace::OverModel);
        EXPECT_LT(panel.height(), docked);
        EXPECT_EQ(OnScreen(panel), landing);
        EXPECT_TRUE(OnScreen(workspace).contains(OnScreen(panel))) << panel.geometry().bottom();

        Choose(panel, "right");
        const QRect screen = workspace.screen()->availableGeometry();
        DragHeader(panel, {300, screen.bottom() - 5});
        ASSERT_EQ(SavedPanelPlace(), PanelPlace::Window);
        EXPECT_EQ(OnScreen(panel), landing);
        EXPECT_LE(OnScreen(panel).bottom(), screen.bottom());
        panel.reject();
    });
}

TEST_F(DesktopPanelPlaceTest, ADockedPanelIsAsWideAsItsColumn) {
    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        Choose(panel, "left");
        auto* dock = workspace.findChild<QDockWidget*>(QStringLiteral("panelDock"));
        workspace.resizeDocks({dock}, {420}, Qt::Horizontal);
        Settle();
        EXPECT_NEAR(panel.width(), 420, 4);
        workspace.resize(1200, 600);
        Settle();
        EXPECT_EQ(OnScreen(panel), OnScreen(*PanelColumn(workspace)));
        const auto* ok = panel.findChild<QPushButton*>(QStringLiteral("okButton"));
        EXPECT_TRUE(OnScreen(panel).contains(OnScreen(*ok))) << "the buttons stay in sight";
        panel.reject();
    });
}

} // namespace
