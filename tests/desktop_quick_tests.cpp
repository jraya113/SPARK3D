// The command search, Enter to repeat, and the sizes in the status bar.
#include "command_catalog.hpp"
#include "command_search.hpp"
#include "desktop_test_fixture.hpp"
#include "live_readout.hpp"
#include "plugin_window.hpp"
#include "spark3d/ui/shell/command_matching.hpp"
#include "spark3d/ui/shell/command_registry.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QClipboard>
#include <QKeyEvent>
#include <QLocale>
#include <QMenu>
#include <QTimer>
#include <QTreeWidget>

#include <vtkGenericOpenGLRenderWindow.h>

#include <set>

namespace {

using spark3d::ui::desktop::CommandSearch;
using spark3d::ui::desktop::LiveReadout;
using spark3d::viewport::ViewportWidget;

class DesktopQuickTest : public DesktopWorkspaceTest {
protected:
    DesktopQuickTest() {
        workspace.resize(1360, 800);
        workspace.show();
        QApplication::processEvents();
        view = new ViewportWidget; // Never draws, so that no graphics driver is needed
        workspace.AttachViewport(view);
        view->hide();
        view->renderWindow()->SetSize(1000, 600);
    }

    void Type(const char* text) { workspace.findChild<QLineEdit*>(QStringLiteral("commandSearch"))->setText(QString::fromLatin1(text)); }
    void Press(int key) { QTest::keyClick(workspace.findChild<QLineEdit*>(QStringLiteral("commandSearch")), static_cast<Qt::Key>(key)); }
    /// Chooses Shadows from the search, and closes its list with Esc. Returns where the list was, below the button.
    QPoint ShadowsFromSearch() {
        const auto& button = *workspace.findChild<QToolButton*>(QStringLiteral("shadowsButton"));
        QPoint place(-10000, -10000);
        QTimer watch; // The list runs its own event loop until it is closed.
        QObject::connect(&watch, &QTimer::timeout, &workspace, [&]() {
            if (button.menu()->isVisible()) {
                watch.stop();
                place = button.menu()->pos() - button.mapToGlobal(QPoint(0, button.height()));
                EXPECT_TRUE(button.isVisible());
                QTest::keyClick(button.menu(), Qt::Key_Escape);
            }
        });
        watch.start(5);
        Type("shadows");
        EXPECT_EQ(FirstFound(), QStringLiteral("Shadows"));
        Press(Qt::Key_Return);
        QApplication::processEvents();
        return place;
    }
    [[nodiscard]] QTreeWidget* List() { return workspace.findChild<QTreeWidget*>(QStringLiteral("commandSearchList")); }
    [[nodiscard]] QString FirstFound() { return List()->topLevelItem(0)->text(0); }

    void KeyInView(int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, key, modifiers);
        QApplication::sendEvent(view, &event);
        QApplication::processEvents();
    }

    /// The opened of the panel that `start` opens, or nothing. A panel runs its own event loop until it is closed.
    QString TitleOpenedBy(const std::function<void()>& start, const std::function<void()>& look = {}) {
        QString opened;
        QTimer watch;
        QObject::connect(&watch, &QTimer::timeout, &workspace, [&]() {
            if (auto* panel = OpenPanel()) {
                opened = panel->windowTitle();
                if (look) {
                    look();
                }
                panel->reject();
            }
        });
        watch.start(50);
        start();
        QTest::qWait(200);
        return opened;
    }

    [[nodiscard]] LiveReadout* Readout() { return workspace.findChild<LiveReadout*>(QStringLiteral("liveReadout")); }
    /// Waits until the sizes are measured.
    bool Says(const QString& text) {
        return QTest::qWaitFor([&]() { return Readout()->Sizes().contains(text); }, 5000);
    }
    /// The sizes, once they are measured.
    [[nodiscard]] QString Sizes() {
        static_cast<void>(QTest::qWaitFor([this]() { return !Readout()->Sizes().isEmpty(); }, 5000));
        return Readout()->Sizes();
    }

    ViewportWidget* view = nullptr;
};

} // namespace

TEST_F(DesktopQuickTest, SearchStartsASketch) {
    AddBox(10, 10, 10);
    for (const char* text : {"start 2d sketch", "sketch on face"}) {
        Type(text);
        EXPECT_EQ(FirstFound(), QStringLiteral("Sketch on Face")) << text;
        EXPECT_EQ(List()->topLevelItem(0)->text(1), QStringLiteral("3D Model")) << text;
    }
    bool refused = false;
    QObject::connect(workspace.findChild<CommandSearch*>(), &CommandSearch::Refused, &workspace, [&refused]() { refused = true; });
    Press(Qt::Key_Return);
    EXPECT_FALSE(refused);
}

TEST_F(DesktopQuickTest, SearchKnowsOtherWordsAndForgivesSlips) {
    AddBox(10, 10, 10);
    Type("bevel");
    EXPECT_TRUE(List()->isVisible());
    EXPECT_EQ(FirstFound(), QStringLiteral("Chamfer"));
    EXPECT_EQ(List()->topLevelItem(0)->text(2), QStringLiteral("CH"));
    Type("filet");
    EXPECT_EQ(FirstFound(), QStringLiteral("Fillet"));
    Type("bayonet");
    EXPECT_EQ(FirstFound(), QStringLiteral("Twist Lock"));
    Press(Qt::Key_Escape);
    EXPECT_FALSE(List()->isVisible());
}

TEST_F(DesktopQuickTest, SearchOpensTheListOfACommandThatOnlyHasOne) {
    AddBox(10, 10, 10);
    Type("Shadows");
    ASSERT_EQ(FirstFound(), QStringLiteral("Shadows"));
    QStringList entries;
    QTimer watch;
    QObject::connect(&watch, &QTimer::timeout, &workspace, [&entries]() {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            for (const auto* action : menu->actions()) {
                entries << action->objectName();
            }
            menu->close();
        }
    });
    watch.start(20);
    Press(Qt::Key_Return);
    QTest::qWait(200);
    EXPECT_TRUE(entries.contains(QStringLiteral("allShadowsButton"))) << Error();
}

TEST_F(DesktopQuickTest, EveryCommandWithOtherWordsExists) {
    std::set<std::string> labels;
    for (const auto& command : workspace.Commands()) {
        labels.insert(command.label);
    }
    for (const auto& command : spark3d::ui::shell::CommandRegistry::Instance().AllCommands()) {
        labels.insert(command.label);
    }
    for (const auto& addon : spark3d::ui::desktop::BundledPlugins()) { // Their commands are there once they are switched on.
        for (const auto& command : addon.plugin.value.commands) {
            labels.insert(command.title);
        }
    }
    for (const auto label : spark3d::ui::shell::CommandsWithOtherWords()) {
        EXPECT_TRUE(labels.contains(std::string(label))) << label;
    }
}

TEST_F(DesktopQuickTest, SearchFollowsCommandsThatComeAndGo) {
    using namespace spark3d::ui::desktop;
    const CatalogCommand drill{"plugin.holes.drill", "Bolt Circle", "Addons", "hole", CommandPlace::Model, {}};
    CommandCatalog catalog;
    QWidget window;
    QLineEdit field(&window);
    CommandSearch search(
        field, [&catalog]() { return &catalog; }, [](const CatalogCommand&) { return SearchContext(); },
        [](const CatalogCommand&) { return QString(); }, &window);
    QString chosen;
    QObject::connect(&search, &CommandSearch::Chosen, &window, [&chosen](const QString& id) { chosen = id; });

    field.setText(QStringLiteral("bolt circle"));
    QTest::keyClick(&field, Qt::Key_Return);
    EXPECT_TRUE(chosen.isEmpty());

    catalog.Add(drill);
    field.setText(QStringLiteral("bolt circl"));
    catalog = CommandCatalog(); // Gone while the list still shows it
    QTest::keyClick(&field, Qt::Key_Return);
    EXPECT_TRUE(chosen.isEmpty());

    catalog.Add(drill);
    field.setText(QStringLiteral("bolt circle"));
    QTest::keyClick(&field, Qt::Key_Return);
    EXPECT_EQ(chosen, drill.id);
}

TEST_F(DesktopQuickTest, ArrowKeysMarkAnotherCommand) {
    AddBox(10, 10, 10);
    Type("fillet");
    ASSERT_GT(List()->topLevelItemCount(), 1);
    Press(Qt::Key_Down);
    EXPECT_EQ(List()->indexOfTopLevelItem(List()->currentItem()), 1);
    Press(Qt::Key_Up);
    Press(Qt::Key_Up);
    EXPECT_EQ(List()->indexOfTopLevelItem(List()->currentItem()), List()->topLevelItemCount() - 1);
}

TEST_F(DesktopQuickTest, CommandsThatCannotRunSayWhy) {
    AddBox(10, 10, 10);
    Type("Constrain");
    ASSERT_EQ(FirstFound(), QStringLiteral("Constrain"));
    EXPECT_NE(List()->topLevelItem(0)->text(1).indexOf(QStringLiteral("only in an assembly")), -1);
    status.clear();
    Press(Qt::Key_Return);
    EXPECT_NE(status.find("only in an assembly"), std::string::npos) << status;
}

TEST_F(DesktopQuickTest, EnterRepeatsTheLastCommand) {
    EXPECT_EQ(TitleOpenedBy([this]() { KeyInView(Qt::Key_Return); }), QString()) << "nothing to repeat yet";
    AddBox(10, 10, 10);
    const QString opened = TitleOpenedBy([this]() { Run("model.shell"); });
    ASSERT_FALSE(opened.isEmpty()) << status;
    EXPECT_EQ(TitleOpenedBy([this]() { KeyInView(Qt::Key_Return, Qt::ShiftModifier); }), QString());
    EXPECT_EQ(TitleOpenedBy([this]() { KeyInView(Qt::Key_Return); }), opened) << status;
}

TEST_F(DesktopQuickTest, EnterRepeatsAButtonOfTheRibbon) {
    auto* button = workspace.findChild<QToolButton*>(QStringLiteral("sheetDefaultsButton")); // Not in the command registry
    emit button->pressed(); // click() of a hidden button does not always say so
    EXPECT_FALSE(TitleOpenedBy([this]() { KeyInView(Qt::Key_Return); }).isEmpty()) << status;
}

TEST_F(DesktopQuickTest, ListFromTheSearchOpensAtItsButton) {
    const auto* button = workspace.findChild<QToolButton*>(QStringLiteral("shadowsButton"));
    ASSERT_FALSE(button->isVisible()) << "its tab has not been shown yet";
    for (int i = 0; i < 2; ++i) {
        const QPoint place = ShadowsFromSearch();
        EXPECT_LE(place.manhattanLength(), 4) << place.x() << ", " << place.y();
        EXPECT_GT(button->mapTo(&workspace, QPoint()).x(), 0);
    }
}

TEST_F(DesktopQuickTest, ListFromTheSearchOpensAtItsButtonInAFoldedPanel) {
    workspace.resize(700, 800);
    QApplication::processEvents();
    const QPoint place = ShadowsFromSearch();
    EXPECT_LE(place.manhattanLength(), 4) << place.x() << ", " << place.y();
    EXPECT_FALSE(workspace.findChild<QToolButton*>(QStringLiteral("shadowsButton"))->isVisible()) << "folded again";
    EXPECT_EQ(QApplication::activePopupWidget(), nullptr);
}

// The windows of the tests cannot hold the mouse as those of Windows do, so this looks at what Qt goes by.
TEST_F(DesktopQuickTest, AKeyThatClosesAListLeavesNoClickBehind) {
    auto* menu = workspace.findChild<QToolButton*>(QStringLiteral("workspaceButton"))->menu();
    menu->popup(workspace.mapToGlobal(QPoint(50, 50)));
    EXPECT_FALSE(menu->testAttribute(Qt::WA_NoMouseReplay));
    QTest::mouseMove(menu, QPoint(5, 5));
    EXPECT_FALSE(menu->testAttribute(Qt::WA_NoMouseReplay)) << "a click beside it still reaches what lies below";
    QTest::keyClick(menu, Qt::Key_Escape);
    EXPECT_FALSE(menu->isVisible());
    EXPECT_TRUE(menu->testAttribute(Qt::WA_NoMouseReplay));
    menu->popup(workspace.mapToGlobal(QPoint(50, 50)));
    QTest::mouseMove(menu, QPoint(6, 6));
    EXPECT_FALSE(menu->testAttribute(Qt::WA_NoMouseReplay)) << "the mouse takes it back";
    menu->close();
}

TEST_F(DesktopQuickTest, StatusBarShowsSizes) {
    const auto body = AddBox(10, 20, 30);
    EXPECT_TRUE(Readout()->isHidden());

    Select(EdgeAt(body, {0, 0, 15}));
    EXPECT_TRUE(Says(QStringLiteral("30 mm"))) << Readout()->Sizes().toStdString();
    EXPECT_FALSE(Readout()->isHidden());
    Readout()->click();
    EXPECT_EQ(QApplication::clipboard()->text(), Readout()->Sizes());

    workspace.Select({});
    EXPECT_TRUE(Readout()->isHidden());

    Select(Face(body, {0, 0, 1}));
    Select(Face(body, {0, 0, -1}), true);
    EXPECT_TRUE(Says(QStringLiteral("30 mm"))) << Readout()->Sizes().toStdString();
    Select(Face(body, {1, 0, 0}), true);
    EXPECT_TRUE(Says(QStringLiteral("3 faces"))) << Readout()->Sizes().toStdString();
    EXPECT_TRUE(Says(QLocale().toString(1000))) << Readout()->Sizes().toStdString(); // 200 + 200 + 600
    bool wasHidden = false;
    TitleOpenedBy([this]() { Run("model.shell"); }, [&]() { wasHidden = Readout()->isHidden(); });
    EXPECT_TRUE(wasHidden);
    EXPECT_FALSE(Sizes().isEmpty()) << "comes back after the command";
}
