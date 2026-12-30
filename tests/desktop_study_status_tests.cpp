// The signs of the studies in the browser, suppressed items, and the solver log.
#include "desktop_test_fixture.hpp"

#include "spark3d/simulation/run_study.hpp"

#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTabWidget>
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
        workspace.show();
    }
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

} // namespace
