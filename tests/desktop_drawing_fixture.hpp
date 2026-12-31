#pragma once

#include "desktop_test_fixture.hpp"

#include "drawing_canvas.hpp"
#include "spark3d/drawing/drawing_file.hpp"

#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTabBar>
#include <QTabWidget>

namespace {

using spark3d::drawing::DimensionKind;
using spark3d::drawing::FindView;
using spark3d::drawing::FromSheet;
using spark3d::drawing::Projection;
using spark3d::drawing::Sheet;
using spark3d::drawing::ToSheet;
using spark3d::drawing::View;
using spark3d::drawing::ViewKind;
using spark3d::kernel::Vec2;
using spark3d::ui::desktop::DrawingCanvas;

class DesktopDrawingTest : public DesktopWorkspaceTest {
protected:
    DesktopDrawingTest() {
        spark3d::drawing::Model::patience = std::chrono::seconds(60); // Each view is ready when its command ends.
        workspace.resize(1400, 900);
        AddBox(60, 40, 20);
        OpenTab(QStringLiteral("Drawing"));
    }

    void OpenTab(const QString& name) {
        auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        for (int i = 0; i < ribbon->count(); ++i) {
            // The Drawing tab is called Place Views while the sheet is shown.
            if (ribbon->tabText(i) == name || (name == QStringLiteral("Drawing") && ribbon->tabText(i) == QStringLiteral("Place Views"))) {
                ribbon->setCurrentIndex(i);
                return;
            }
        }
        FAIL() << name.toStdString();
    }

    DrawingCanvas& Canvas() { return *workspace.findChild<DrawingCanvas*>(QStringLiteral("drawingCanvas")); }
    const Sheet& TheSheet() { return Canvas().CurrentSheet(); }

    /// A place in the coordinates of a view, on the sheet.
    Vec2 At(int view, double u, double v) { return ToSheet(*FindView(TheSheet(), view), {u, v}); }

    void Move(const Vec2& at) {
        QMouseEvent move(QEvent::MouseMove, Canvas().ToScreen(at), Canvas().mapToGlobal(Canvas().ToScreen(at)), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&Canvas(), &move);
    }
    void Mouse(QEvent::Type type, const Vec2& at) {
        const QPointF place = Canvas().ToScreen(at);
        QMouseEvent event(type, place, Canvas().mapToGlobal(place), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&Canvas(), &event);
    }
    void ClickAt(const Vec2& at) {
        Move(at);
        Mouse(QEvent::MouseButtonPress, at);
        Mouse(QEvent::MouseButtonRelease, at);
    }
    void DoubleClickAt(const Vec2& at) {
        ClickAt(at);
        Mouse(QEvent::MouseButtonDblClick, at);
        Mouse(QEvent::MouseButtonRelease, at);
    }
    void Drag(const Vec2& from, const Vec2& to) {
        Move(from);
        Mouse(QEvent::MouseButtonPress, from);
        Mouse(QEvent::MouseMove, {0.5 * (from.u + to.u), 0.5 * (from.v + to.v)});
        Mouse(QEvent::MouseMove, to);
        Mouse(QEvent::MouseButtonRelease, to);
    }
    /// Runs `open`, which shows a panel, and hands the panel to `use`.
    void WithPanel(const std::function<void()>& open, const std::function<void(QDialog&)>& use) {
        bool seen = false;
        QTimer::singleShot(0, [&]() {
            if (auto* panel = OpenDialog()) {
                seen = true;
                use(*panel);
            }
        });
        open();
        EXPECT_TRUE(seen) << status;
    }
    void Edit(int id, const std::map<QString, double>& values) {
        WithPanel([&]() { emit Canvas().EditRequested(id); }, [&](QDialog& panel) { Accept(panel, values); });
    }

    /// Beside the base view that a panel is placing.
    void ClickBeside(double u, double v) {
        if (Canvas().width() < 600) {
            // Nothing has laid it out yet, and the cube would cover half of a small sheet. A hidden one hears of its size later.
            QResizeEvent resize({1200, 850}, Canvas().size());
            Canvas().resize(1200, 850);
            QApplication::sendEvent(&Canvas(), &resize);
        }
        const Vec2 base = Canvas().CurrentPlacing()->base;
        ClickAt({base.u + u, base.v + v});
    }
    /// The front, and what is above it, beside it and in the corner.
    void AddFourViews(const std::map<QString, double>& values = {}) {
        ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
            ClickBeside(0, 90);
            ClickBeside(150, 0);
            ClickBeside(140, 90);
            Accept(panel, values);
        });
        EXPECT_GE(TheSheet().views.size(), 4U) << refusal;
    }

    /// One view from above at 1:1.
    int AddTopView() {
        ClickAndAccept(QStringLiteral("baseViewsButton"), {{"orientation", 4}, {"scale", 6}});
        EXPECT_EQ(TheSheet().views.size(), 1U) << refusal;
        EXPECT_DOUBLE_EQ(TheSheet().views.back().scale, 1.0);
        return TheSheet().views.back().id;
    }

    /// Every entry of a menu, with those of the menus in it.
    static void Collect(const QMenu& menu, QList<QAction*>& into) {
        for (auto* action : menu.actions()) {
            if (action->menu()) {
                Collect(*action->menu(), into);
            } else if (!action->isSeparator()) {
                into << action;
            }
        }
    }
    /// Right-clicks, notes what the menu offers and chooses `entry`, if any.
    void RightClick(const Vec2& at, const QString& entry = {}) {
        offered.clear();
        Move(at);
        QTimer::singleShot(0, [this, entry]() {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            ASSERT_NE(menu, nullptr);
            QList<QAction*> actions;
            Collect(*menu, actions);
            QAction* chosen = nullptr;
            for (auto* action : actions) {
                offered << action->text();
                chosen = action->text() == entry ? action : chosen;
            }
            if (chosen) {
                chosen->trigger();
            }
            menu->close();
            EXPECT_TRUE(chosen || entry.isEmpty()) << entry.toStdString() << " is not in " << offered.join(QStringLiteral(", ")).toStdString();
        });
        const QPointF place = Canvas().ToScreen(at);
        QMouseEvent press(QEvent::MouseButtonPress, place, Canvas().mapToGlobal(place), Qt::RightButton, Qt::RightButton, Qt::NoModifier);
        QApplication::sendEvent(&Canvas(), &press);
        QApplication::processEvents();
    }

    QStringList offered; // By the menu
};

} // namespace
