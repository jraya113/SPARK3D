#include "desktop_test_fixture.hpp"

#include "settings.hpp"
#include "spark3d/ui/desktop/marking_menu_widget.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "theme.hpp"
#include "title_label.hpp"

#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QTabWidget>

namespace {

using spark3d::ui::desktop::MarkingMenuWidget;
using spark3d::ui::shell::SelectionContext;
using spark3d::ui::shell::WorkbenchContext;

/// The look and the workflow of the window, as opposed to what the commands build.
class DesktopInterfaceTest : public DesktopWorkspaceTest {
protected:
    DesktopInterfaceTest() {
        workspace.resize(1360, 800);
        workspace.show();
        QApplication::processEvents();
    }

    QTabWidget* Ribbon() { return workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon")); }

    static QPushButton* Ok(QDialog& panel) { return panel.findChild<QPushButton*>(QStringLiteral("okButton")); }
};

TEST_F(DesktopInterfaceTest, PanelLiesOverTheViewAndKeepsItUsable) {
    AddBox(40, 40, 20);
    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        EXPECT_FALSE(panel.isModal());
        EXPECT_FALSE(panel.isWindow());
        EXPECT_TRUE(workspace.centralWidget()->geometry().contains(panel.geometry()));
        panel.reject();
    });
    EXPECT_EQ(session.ListFeatures().size(), 1u);
}

TEST_F(DesktopInterfaceTest, EdgesPickedInTheOpenPanelAreAllRounded) {
    const auto box = AddBox(40, 40, 20);
    std::vector<std::string> upright;
    for (const auto& edge : session.ListEdges(box)) {
        upright.push_back(edge.id);
    }
    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        EXPECT_FALSE(Ok(panel)->isEnabled());
        Select(upright.at(0));
        EXPECT_TRUE(Ok(panel)->isEnabled());
        Select(upright.at(1), true);
        panel.accept();
    });
    ExpectAdded(FeatureType::Fillet, 2);
    const double both = Volume(box);
    ASSERT_TRUE(session.Undo().ok);
    workspace.RefreshFromDocument();
    Select(upright.at(0));
    ClickAndAccept(QStringLiteral("filletButton"));
    EXPECT_LT(both, Volume(box) - 1.0);
}

TEST_F(DesktopInterfaceTest, EmptyTickBoxesCanBeSeen) {
    AddBox(10, 10, 10);
    ClickAndUse(QStringLiteral("massPropertiesButton"), [](QDialog& panel) {
        auto* box = panel.findChild<QCheckBox*>(QStringLiteral("keepCenter"));
        ASSERT_NE(box, nullptr);
        const auto strongest = [&]() { // How far the box at the left stands out from what is around it
            const QImage picture = box->grab().toImage();
            const int around = qGray(picture.pixel(picture.width() - 1, 0));
            int most = 0;
            for (int y = 0; y < picture.height(); ++y) {
                for (int x = 0; x < 12; ++x) {
                    most = std::max(most, std::abs(qGray(picture.pixel(x, y)) - around));
                }
            }
            return most;
        };
        box->setChecked(false);
        EXPECT_GT(strongest(), 70);
        box->setChecked(true);
        EXPECT_GT(strongest(), 70);
        panel.reject();
    });
    for (const char* mark : {"light", "dark"}) {
        EXPECT_FALSE(QImage(QStringLiteral(":/spark3d/ui/icons/check-%1.png").arg(QLatin1String(mark))).isNull());
    }
}

TEST_F(DesktopInterfaceTest, OpeningACommandClosesThePanelOfTheLastOne) {
    AddBox(40, 40, 20);
    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.windowTitle(), QStringLiteral("Fillet"));
        Click(QStringLiteral("boxButton"));
    });
    QApplication::processEvents();
    EXPECT_EQ(OpenDialog(), nullptr);
    EXPECT_NE(status.find("bottom of the box"), std::string::npos) << status;
}

TEST_F(DesktopInterfaceTest, FeaturesAreNumberedAndCanBeEditedSuppressedAndDeleted) {
    const auto box = AddBox(40, 40, 20);
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("holeButton"), {{"diameter", 8}, {"extent", 1}});
    const double narrow = Volume(box);
    ASSERT_NE(Row("Hole1"), nullptr);

    auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr) << status;
        auto* diameter = panel->findChild<QDoubleSpinBox*>(QStringLiteral("diameter"));
        ASSERT_NE(diameter, nullptr);
        EXPECT_DOUBLE_EQ(diameter->value(), 8.0);
        diameter->setValue(12.0);
        panel->accept();
    });
    emit browser->itemDoubleClicked(Row("Hole1"), 0);
    QApplication::processEvents();
    EXPECT_LT(Volume(box), narrow) << status;
    EXPECT_EQ(session.ListFeatures().size(), 2u);

    workspace.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&workspace));
    browser->setFocus();
    browser->setCurrentItem(Row("Hole1"));
    QTest::keyClick(browser, Qt::Key_Delete);
    QApplication::processEvents();
    EXPECT_EQ(session.ListFeatures().size(), 1u) << status;
    EXPECT_NEAR(Volume(box), 32000.0, 1.0e-6);
}

TEST_F(DesktopInterfaceTest, RibbonFoldsInsteadOfCuttingButtonsOff) {
    auto* page = Ribbon()->widget(0);
    const auto cutOff = [&]() {
        int count = 0;
        for (const auto* button : page->findChildren<QToolButton*>()) {
            if (button->isVisible()) {
                count += button->mapTo(page, button->rect().topRight()).x() > page->width() ? 1 : 0;
            }
        }
        return count;
    };
    auto* last = workspace.findChild<QToolButton*>(QStringLiteral("trimButton"));
    // Windows may give the new size a moment later.
    const auto shows = [&]() { return QTest::qWaitFor([&]() { return last->isVisible(); }, 3000); };
    constexpr int kRoomy = 6000; // Enough for every panel, also with the wide font of a Windows server
    workspace.resize(kRoomy, 800);
    EXPECT_TRUE(shows()) << page->sizeHint().width() << " needed, " << page->width() << " there";
    EXPECT_EQ(cutOff(), 0);
    workspace.resize(800, 700);
    QApplication::processEvents();
    EXPECT_FALSE(last->isVisible());
    EXPECT_EQ(cutOff(), 0);
    EXPECT_LE(workspace.width(), 800);
    workspace.resize(kRoomy, 800);
    EXPECT_TRUE(shows()) << page->sizeHint().width() << " needed, " << page->width() << " there";
}

TEST_F(DesktopInterfaceTest, ASmallWindowShowsTheTitleAndEveryButtonAtTheTop) {
    const auto* bar = workspace.findChild<QWidget*>(QStringLiteral("InventorQAT"));
    const auto* label = dynamic_cast<spark3d::ui::desktop::TitleLabel*>(workspace.findChild<QLabel*>(QStringLiteral("documentTitle")));
    const auto* last = workspace.findChild<QToolButton*>(QStringLiteral("tabletModeButton"));
    ASSERT_TRUE(bar && label && last);
    for (const int width : {1360, 1024}) {
        workspace.resize(width, 760);
        // Windows may give the new size a moment later.
        EXPECT_TRUE(QTest::qWaitFor([&]() { return bar->width() == width && last->isVisible(); }, 3000)) << width << ", the bar has " << bar->width();
        EXPECT_LE(last->geometry().right(), bar->width()) << width;
        EXPECT_TRUE(label->Shown().startsWith(QStringLiteral("Part1"))) << width << ": " << label->Shown().toStdString();
        EXPECT_FALSE(label->Shown().contains(QChar(0x2026))) << label->Shown().toStdString();
        for (const auto* name : {"materialChoice", "appearanceChoice", "selectionFilter", "commandSearch"}) {
            EXPECT_GE(workspace.findChild<QWidget*>(QString::fromLatin1(name))->width(), 90) << name << " at " << width;
        }
    }
}

TEST_F(DesktopInterfaceTest, ALongNameKeepsItsBeginningAndItsEnd) {
    spark3d::ui::desktop::TitleLabel label(nullptr);
    const QString name = QStringLiteral("Gearbox of the conveyor in hall 2, left side *");
    label.SetTitle(name + QStringLiteral("  -  Spark Designer"), name);
    label.resize(2000, 20);
    EXPECT_EQ(label.Shown(), label.text());
    label.resize(150, 20);
    EXPECT_TRUE(label.Shown().startsWith(QStringLiteral("Gear"))) << label.Shown().toStdString();
    EXPECT_TRUE(label.Shown().endsWith(QStringLiteral("*"))) << label.Shown().toStdString();
    EXPECT_LE(label.fontMetrics().horizontalAdvance(label.Shown()), 150);
}

TEST_F(DesktopInterfaceTest, EveryRibbonButtonHasAnIconAndATip) {
    int seen = 0;
    for (int tab = 0; tab < Ribbon()->count(); ++tab) {
        for (const auto* button : Ribbon()->widget(tab)->findChildren<QToolButton*>()) {
            if (button->objectName().isEmpty()) {
                continue;
            }
            EXPECT_FALSE(button->icon().isNull()) << button->objectName().toStdString();
            EXPECT_FALSE(button->toolTip().isEmpty()) << button->objectName().toStdString();
            ++seen;
        }
    }
    EXPECT_GT(seen, 80);
}

TEST_F(DesktopInterfaceTest, EveryBrowserRowHasAnIcon) {
    AddBox(40, 40, 20);
    FeatureNode ball;
    ball.type = FeatureType::Sphere;
    ball.parameters = {{"radius", 5.0}};
    ASSERT_TRUE(session.AddFeature(ball).ok);
    FeatureNode join;
    join.type = FeatureType::Boolean;
    join.targetBodyId = session.ListBodies().front().id;
    join.toolBodyId = LastBody();
    const auto joined = session.AddFeature(join);
    ASSERT_TRUE(joined.ok) << joined.error;
    workspace.RefreshFromDocument();
    int rows = 0;
    for (QTreeWidgetItemIterator it(workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"))); *it; ++it) {
        EXPECT_FALSE((*it)->icon(0).isNull()) << (*it)->text(0).toStdString();
        ++rows;
    }
    EXPECT_GT(rows, 12);
}

TEST_F(DesktopInterfaceTest, ThemeIsRemembered) {
    Click(QStringLiteral("darkThemeButton"));
    const QColor dark = QApplication::palette().color(QPalette::Window);
    {
        DocumentSession other;
        DesktopWorkspace next{other};
        EXPECT_EQ(QApplication::palette().color(QPalette::Window), dark);
    }
    Click(QStringLiteral("lightThemeButton"));
    EXPECT_GT(QApplication::palette().color(QPalette::Window).lightness(), dark.lightness());
}

TEST_F(DesktopInterfaceTest, BlueprintIsRememberedAndDrawsSketchesInWhite) {
    using namespace spark3d::ui::desktop;
    namespace icons = spark3d::ui::icons;
    Click(QStringLiteral("blueprintThemeButton"));
    const QColor blueprint = QApplication::palette().color(QPalette::Window);
    EXPECT_GT(blueprint.blue(), 2 * blueprint.red());
    EXPECT_EQ(CurrentTheme().sketchFree, QColor(Qt::white));
    EXPECT_EQ(CurrentTheme().sketchHeld, QColor(Qt::white));
    EXPECT_EQ(icons::DesktopIconTheme(), icons::IconTheme::DesktopBlueprint);
    EXPECT_TRUE(Settings().value(QStringLiteral("darkTheme")).toBool()) << "Older versions show their dark theme";
    {
        DocumentSession other;
        DesktopWorkspace next{other};
        EXPECT_EQ(QApplication::palette().color(QPalette::Window), blueprint);
    }
    Settings().setValue(QStringLiteral("darkTheme"), false); // An older version went back to light.
    EXPECT_EQ(RememberedTheme(), ThemeName::Light);
    Click(QStringLiteral("lightThemeButton"));
}

TEST_F(DesktopInterfaceTest, CommandSearchRunsTheCommand) {
    auto* search = workspace.findChild<QLineEdit*>(QStringLiteral("commandSearch"));
    ASSERT_NE(search, nullptr);
    search->setText(QStringLiteral("Cylinder"));
    QTest::keyClick(search, Qt::Key_Return);
    QApplication::processEvents();
    EXPECT_NE(status.find("bottom of the cylinder"), std::string::npos) << status;
}

TEST_F(DesktopInterfaceTest, HomePageListsRecentFiles) {
    AddBox(10, 10, 10);
    const QString path = folder.filePath(QStringLiteral("bracket.SPARK"));
    PickFile(path);
    Run("file.save");
    Click(QStringLiteral("homeTab"));
    auto* home = workspace.findChild<QWidget*>(QStringLiteral("homePage"));
    auto* recent = workspace.findChild<QListWidget*>(QStringLiteral("recentFiles"));
    EXPECT_TRUE(home->isVisible());
    EXPECT_EQ(home->findChild<QLabel*>(QStringLiteral("homeLogo")), nullptr);
    ASSERT_GE(recent->count(), 1);
    EXPECT_TRUE(recent->item(0)->text().startsWith(QStringLiteral("bracket.SPARK")));

    Run("file.new");
    EXPECT_TRUE(session.ListBodies().empty());
    Click(QStringLiteral("homeTab"));
    emit recent->itemActivated(recent->item(0));
    QApplication::processEvents();
    EXPECT_EQ(session.ListBodies().size(), 1u) << status;
    EXPECT_FALSE(home->isVisible());
}

TEST_F(DesktopInterfaceTest, MarkingMenuPicksByClickAndByStroke) {
    MarkingMenuWidget menu;
    QString picked;
    QObject::connect(&menu, &MarkingMenuWidget::CommandTriggered, [&](const QString& id) { picked = id; });
    const QPoint stroke{0, -90};

    menu.ShowAt({400, 400}, SelectionContext::Edge, WorkbenchContext::Part);
    QTest::mouseRelease(&menu, Qt::RightButton, {}, menu.Center()); // The click that opened it
    EXPECT_TRUE(menu.isVisible());
    QTest::mouseMove(&menu, menu.Center() + stroke);
    QTest::mouseClick(&menu, Qt::LeftButton, {}, menu.Center() + stroke);
    EXPECT_EQ(picked, QStringLiteral("model.fillet"));
    EXPECT_FALSE(menu.isVisible());

    picked.clear();
    menu.ShowAt({400, 400}, SelectionContext::PlanarFace, WorkbenchContext::Part);
    QTest::mouseMove(&menu, menu.Center() + stroke);
    QTest::mouseRelease(&menu, Qt::RightButton, {}, menu.Center() + stroke);
    EXPECT_EQ(picked, QStringLiteral("model.extrude"));
    EXPECT_FALSE(menu.isVisible());
}

} // namespace
