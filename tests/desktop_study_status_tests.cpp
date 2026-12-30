// The signs of the studies in the browser, suppressed items, and the solver log.
#include "desktop_test_fixture.hpp"

#include "spark3d/simulation/run_study.hpp"
#include "spark3d/ui/desktop/marking_menu_widget.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <algorithm>

#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QSlider>
#include <QTabBar>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>

namespace {

class StudyStatusTest : public DesktopWorkspaceTest {
protected:
    StudyStatusTest() {
        workspace.resize(1400, 900);
        body = AddBox(100, 10, 10);
        auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        for (int i = 0; i < ribbon->count(); ++i) {
            if (ribbon->tabText(i) == QStringLiteral("Simulate")) {
                ribbon->setCurrentIndex(i);
            }
        }
    }

    void AddOn(const QString& button, const std::string& face, const std::map<QString, double>& values = {}) {
        Select(face);
        ClickAndAccept(button, values);
        EXPECT_TRUE(Error().empty()) << button.toStdString() << ": " << Error();
    }

    void MakeBar() {
        ClickAndAccept(QStringLiteral("newStudyButton"));
        AddOn(QStringLiteral("fixedSupportButton"), Face(body, {-1, 0, 0}));
        AddOn(QStringLiteral("forceLoadButton"), Face(body, {1, 0, 0}), {{"magnitude", 100.0}, {"direction", 6}});
    }

    QString Tip(const std::string& row) {
        const auto* item = Row(row);
        EXPECT_NE(item, nullptr) << row;
        return item ? item->toolTip(0) : QString();
    }
    QToolButton& Solve() { return *workspace.findChild<QToolButton*>(QStringLiteral("solveButton")); }

    /// Opens the menu of a row and runs one of its commands.
    void Choose(const std::string& row, const QString& command) {
        auto* tree = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
        auto* item = Row(row);
        ASSERT_NE(item, nullptr) << row;
        for (auto* above = item->parent(); above; above = above->parent()) {
            above->setExpanded(true);
        }
        bool found = false;
        QTimer::singleShot(0, [&]() {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            ASSERT_NE(menu, nullptr);
            for (auto* action : menu->actions()) {
                if (action->text() == command && action->isEnabled()) {
                    found = true;
                    menu->close();
                    action->trigger();
                    return;
                }
            }
            menu->close();
        });
        emit tree->customContextMenuRequested(tree->visualItemRect(item).center());
        EXPECT_TRUE(found) << command.toStdString();
    }

    std::string body;
};

TEST_F(StudyStatusTest, TheButtonSaysWhatIsMissing) {
    EXPECT_TRUE(Solve().isEnabled()) << "it starts the first study";
    ClickAndAccept(QStringLiteral("newStudyButton"));
    EXPECT_FALSE(Solve().isEnabled());
    EXPECT_TRUE(Tip("Study 1").contains("Something is missing. Add a support")) << Tip("Study 1").toStdString();
    AddOn(QStringLiteral("fixedSupportButton"), Face(body, {-1, 0, 0}));
    EXPECT_FALSE(Solve().isEnabled());
    EXPECT_TRUE(Solve().toolTip().contains("Add a load")) << Solve().toolTip().toStdString();
    AddOn(QStringLiteral("forceLoadButton"), Face(body, {1, 0, 0}), {{"magnitude", 100.0}});
    EXPECT_TRUE(Solve().isEnabled());
    EXPECT_TRUE(Tip("Study 1").contains("Ready to simulate")) << Tip("Study 1").toStdString();
}

TEST_F(StudyStatusTest, ASuppressedLoadIsCrossedOut) {
    MakeBar();
    Choose("Force 1", QStringLiteral("Suppress"));
    ASSERT_NE(Row("Force 1"), nullptr);
    EXPECT_TRUE(Row("Force 1")->font(0).strikeOut());
    EXPECT_TRUE(Tip("Force 1").contains("Suppressed"));
    EXPECT_FALSE(Solve().isEnabled()) << "nothing loads the part any more";
    Run("edit.undo");
    EXPECT_FALSE(Row("Force 1")->font(0).strikeOut());
    Run("edit.redo");
    Choose("Force 1", QStringLiteral("Unsuppress"));
    EXPECT_FALSE(Row("Force 1")->font(0).strikeOut());
    EXPECT_TRUE(Solve().isEnabled());
}

TEST_F(StudyStatusTest, ALostFaceStopsTheStudy) {
    MakeBar();
    ASSERT_TRUE(session.Undo().ok); // The box is gone, and its faces with it.
    workspace.RefreshFromDocument();
    EXPECT_FALSE(Solve().isEnabled());
    EXPECT_TRUE(Tip("Study 1").contains("Something it uses is gone") || Tip("Study 1").contains("no longer exists")) << Tip("Study 1").toStdString();
}

class SolvedStudyTest : public StudyStatusTest {
protected:
    void SetUp() override {
        ASSERT_TRUE(spark3d::simulation::SolverIsInstalled()) << "CalculiX is not installed. scripts/setup_tools installs it";
        view = new spark3d::viewport::ViewportWidget;
        workspace.AttachViewport(view);
        workspace.show();
    }

    spark3d::viewport::ViewportWidget* view = nullptr; // Owned by the workspace
};

TEST_F(SolvedStudyTest, TheLogOpensOnceAndTheSignsFollow) {
    MakeBar();
    EXPECT_EQ(workspace.findChild<QDockWidget*>(QStringLiteral("solverLogDock")), nullptr);
    Click(QStringLiteral("solveButton"));
    ASSERT_TRUE(Error().empty()) << Error();
    EXPECT_TRUE(Tip("Study 1").contains("Solved")) << Tip("Study 1").toStdString();
    auto* dock = workspace.findChild<QDockWidget*>(QStringLiteral("solverLogDock"));
    ASSERT_NE(dock, nullptr);
    EXPECT_TRUE(dock->isVisible());
    const QString log = workspace.findChild<QPlainTextEdit*>(QStringLiteral("solverLogText"))->toPlainText();
    EXPECT_TRUE(log.contains("Meshing 3D")) << log.left(400).toStdString();
    EXPECT_TRUE(log.contains("Job finished")) << log.right(400).toStdString();
    EXPECT_TRUE(log.contains("Solved in"));

    // The same calculation as before
    Choose("Force 1", QStringLiteral("Suppress"));
    EXPECT_NE(Row("Results (out of date)"), nullptr);
    Choose("Force 1", QStringLiteral("Unsuppress"));
    EXPECT_NE(Row("Results"), nullptr);

    dock->close();
    Click(QStringLiteral("solveButton"));
    EXPECT_FALSE(dock->isVisible()) << "the user closed it";
    Click(QStringLiteral("solverLogButton"));
    EXPECT_TRUE(dock->isVisible());

    Choose("Study 1", QStringLiteral("Delete Results"));
    EXPECT_EQ(Row("Results"), nullptr);
    EXPECT_TRUE(Tip("Study 1").contains("Ready to simulate"));
}

TEST_F(SolvedStudyTest, SavesTheInputForCalculix) {
    MakeBar();
    const QString path = folder.filePath(QStringLiteral("bar.inp"));
    QTimer waits; // The window for the file comes after the one that shows the progress.
    QObject::connect(&waits, &QTimer::timeout, &waits, [&]() {
        if (auto* save = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
            waits.stop();
            NameFile(*save, path);
            static_cast<QDialog*>(save)->accept();
        }
    });
    waits.start(20);
    Click(QStringLiteral("saveInputButton"));
    EXPECT_TRUE(Error().empty()) << Error();
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const QByteArray input = file.readAll();
    EXPECT_TRUE(input.contains("*NODE"));
    EXPECT_TRUE(input.contains("*ELASTIC"));
    EXPECT_TRUE(input.contains("*STEP"));
}

TEST_F(SolvedStudyTest, StudiesHaveAPageWithGroups) {
    auto* pages = workspace.findChild<QTabBar*>(QStringLiteral("browserPages"));
    ASSERT_NE(pages, nullptr);
    EXPECT_FALSE(pages->isHidden());
    EXPECT_EQ(pages->currentIndex(), 1) << "it opens with the Simulate tab";
    MakeBar();
    EXPECT_EQ(Row("End of Part"), nullptr) << "only studies";
    auto* study = Row("Study 1");
    ASSERT_NE(study, nullptr);
    QStringList groups;
    for (int i = 0; i < study->childCount(); ++i) {
        groups << study->child(i)->text(0);
    }
    EXPECT_EQ(groups.join(QLatin1Char('|')).toStdString(), "Materials|Mesh|Supports|Loads");
    ASSERT_NE(Row("Fixed 1"), nullptr);
    EXPECT_EQ(Row("Fixed 1")->parent()->text(0), "Supports");
    EXPECT_EQ(Row("Force 1")->parent()->text(0), "Loads");
    EXPECT_TRUE(study->isExpanded());
    EXPECT_TRUE(Row("Loads")->isExpanded());

    // What the user closes stays closed when the rows are made again.
    Row("Supports")->setExpanded(false);
    ClickAndAccept(QStringLiteral("gravityLoadButton"));
    EXPECT_FALSE(Row("Supports")->isExpanded());
    EXPECT_TRUE(Row("Loads")->isExpanded());

    pages->setCurrentIndex(0);
    EXPECT_NE(Row("End of Part"), nullptr);
    EXPECT_EQ(Row("Force 1")->parent()->text(0), "Study 1");
}

TEST_F(SolvedStudyTest, AProbeIsKeptWithItsValue) {
    MakeBar();
    Click(QStringLiteral("solveButton"));
    ASSERT_TRUE(view->HasResult()) << Error();
    EXPECT_NE(Row("Displacement"), nullptr) << "what the colors can show";
    auto* probe = workspace.findChild<QToolButton*>(QStringLiteral("probeButton"));
    ASSERT_TRUE(probe->isEnabled());
    probe->click();
    view->RestoreCameraState({}); // From the front, the right and above
    const auto state = view->CaptureCameraState();
    const auto box = session.GetBodyBoundingBox(body).value;
    const auto at = spark3d::viewport::ProjectToScreen(state, view->width(), view->height(), {0.3 * box.max.x, 5.0, box.max.z});
    ASSERT_TRUE(at);
    const QPoint place(static_cast<int>(at->x), static_cast<int>(at->y));
    QTest::mouseMove(view, place);
    auto* hint = workspace.findChild<QLabel*>(QStringLiteral("probeHint"));
    ASSERT_NE(hint, nullptr) << "nothing was hit";
    EXPECT_TRUE(hint->text().contains("MPa")) << hint->text().toStdString();
    QTest::mouseClick(view, Qt::LeftButton, {}, place);
    ASSERT_NE(Row("Probes"), nullptr);
    ASSERT_EQ(Row("Probes")->childCount(), 1);
    const QString text = Row("Probes")->child(0)->text(0);
    EXPECT_TRUE(text.startsWith("Probe 1: ") && text.endsWith("MPa")) << text.toStdString();
    EXPECT_NE(Row("Results"), nullptr) << "a probe does not make the results old";
    // M c / I at 30 % of the length: 100 N x 70 mm x 5 mm / 833.3 mm4
    const double value = text.section(QLatin1Char(' '), 2, 2).toDouble();
    EXPECT_NEAR(value, 42.0, 3.0);
    Run("edit.undo");
    EXPECT_EQ(Row("Probes"), nullptr);
}

TEST_F(SolvedStudyTest, TheLegendSetsTheColorsAndCutsTheBody) {
    MakeBar();
    Click(QStringLiteral("solveButton"));
    ASSERT_TRUE(view->HasResult()) << Error();
    auto* legend = workspace.findChild<QWidget*>(QStringLiteral("resultLegend"));
    ASSERT_NE(legend, nullptr);
    EXPECT_FALSE(legend->isHidden());
    auto* high = legend->findChild<QLineEdit*>(QStringLiteral("legendHigh"));
    const QString most = high->text();
    high->clear();
    QTest::keyClicks(high, QStringLiteral("20"));
    QTest::keyClick(high, Qt::Key_Return);
    EXPECT_EQ(high->text(), "20");
    // Below the low end: the colors would have no order, so the old ends come back.
    high->clear();
    QTest::keyClicks(high, QStringLiteral("-5"));
    QTest::keyClick(high, Qt::Key_Return);
    EXPECT_EQ(high->text(), most);
    auto* colors = legend->findChild<QComboBox*>(QStringLiteral("legendColors"));
    colors->setCurrentIndex(2);
    emit colors->activated(2);
    auto* cut = legend->findChild<QComboBox*>(QStringLiteral("legendCut"));
    cut->setCurrentIndex(1);
    emit cut->activated(1);
    EXPECT_TRUE(view->HasResult());
    legend->findChild<QSlider*>(QStringLiteral("legendCutPlace"))->setValue(20);
    EXPECT_TRUE(view->HasResult());
    auto* quantity = legend->findChild<QComboBox*>(QStringLiteral("legendQuantity"));
    const int movement = quantity->findText(QStringLiteral("Displacement"));
    ASSERT_GE(movement, 0);
    quantity->setCurrentIndex(movement);
    emit quantity->activated(movement);
    EXPECT_EQ(workspace.findChild<QComboBox*>(QStringLiteral("resultChoice"))->currentIndex(), movement);
    workspace.findChild<QToolButton*>(QStringLiteral("legendButton"))->click();
    EXPECT_TRUE(legend->isHidden());
}

TEST_F(SolvedStudyTest, ARightClickOnAFaceOffersLoads) {
    ClickAndAccept(QStringLiteral("newStudyButton"));
    Select(Face(body, {0, 0, 1}));
    auto* menu = workspace.findChild<spark3d::ui::desktop::MarkingMenuWidget*>();
    ASSERT_NE(menu, nullptr);
    QTest::mousePress(view, Qt::RightButton, {}, view->rect().center());
    const auto commands = menu->SectorCommandIds();
    const auto offers = [&commands](const char* id) { return std::find(commands.begin(), commands.end(), id) != commands.end(); };
    EXPECT_TRUE(offers("forceLoadButton"));
    EXPECT_TRUE(offers("pressureLoadButton"));
    EXPECT_TRUE(offers("fixedSupportButton"));
    EXPECT_FALSE(offers("temperatureLoadButton")) << "a stress study has no use for it";
    menu->hide();
}

TEST_F(SolvedStudyTest, TheViewZoomsToAFace) {
    MakeBar();
    const auto before = view->CaptureCameraState();
    Choose("Force 1", QStringLiteral("Zoom To Face"));
    QTest::qWait(1500);
    const auto after = view->CaptureCameraState();
    EXPECT_FALSE(before == after);
    const auto at = spark3d::viewport::ProjectToScreen(after, view->width(), view->height(), {100.0, 5.0, 5.0});
    ASSERT_TRUE(at);
    EXPECT_NEAR(at->x, 0.5 * view->width(), 0.05 * view->width());
    EXPECT_NEAR(at->y, 0.5 * view->height(), 0.05 * view->height());
}

} // namespace
