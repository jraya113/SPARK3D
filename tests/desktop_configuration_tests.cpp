// The window with the table of sizes, and the configurations in the model browser.
#include "desktop_test_fixture.hpp"

#include "spark3d/document/project_properties.hpp"

#include <QDir>
#include <QMenu>
#include <QTableWidget>

namespace {

class DesktopConfigurationTest : public DesktopWorkspaceTest {
protected:
    DesktopConfigurationTest() {
        EXPECT_TRUE(session.SetGlobalParameter("width", "40").ok);
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = "Block1";
        f.parameters = {{"dx", 40.0}, {"dy", 10.0}, {"dz", 10.0}};
        f.formulas = {{"dx", "width"}};
        body = session.AddFeature(f).affectedBodyIds.at(0);
        workspace.RefreshFromDocument();
    }

    /// Opens the window and lets `act` use it.
    void Use(const std::function<void(QDialog&, QTableWidget&)>& act) {
        bool done = false;
        QTimer::singleShot(0, [&]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            act(*dialog, *dialog->findChild<QTableWidget*>(QStringLiteral("configurationTable")));
            dialog->accept();
            done = true;
        });
        Click(QStringLiteral("configurationsButton"));
        EXPECT_TRUE(done);
    }

    static void Press(QDialog& dialog, const char* name) { dialog.findChild<QPushButton*>(QString::fromLatin1(name))->click(); }
    static void Type(QTableWidget& table, int row, int column, const char* text) {
        table.item(row, column)->setText(QString::fromLatin1(text));
        QApplication::processEvents();
    }
    static std::string Problem(QDialog& dialog) {
        return dialog.findChild<QLabel*>(QStringLiteral("configurationProblem"))->text().toStdString();
    }

    void MakeTwo() {
        Use([](QDialog& dialog, QTableWidget& table) {
            Press(dialog, "addConfiguration");
            Type(table, 0, 0, "Small");
            Press(dialog, "addConfiguration");
            Type(table, 1, 0, "Large/wide");
            Type(table, 1, 1, "80");
        });
    }

    std::string body;
};

} // namespace

TEST_F(DesktopConfigurationTest, TheTableMakesAndShowsVersions) {
    MakeTwo();
    ASSERT_EQ(session.Configurations().rows.size(), 2u);
    EXPECT_NEAR(Volume(body), 4000.0, 1e-6);
    Use([&](QDialog& dialog, QTableWidget& table) {
        EXPECT_EQ(table.item(1, 0)->text(), QStringLiteral("Large/wide"));
        table.setCurrentCell(1, 0);
        Press(dialog, "useConfiguration");
        EXPECT_NEAR(Volume(body), 8000.0, 1e-6);
        Type(table, 0, 1, "nonsense +");
        EXPECT_NE(Problem(dialog).find("Small"), std::string::npos) << Problem(dialog);
        EXPECT_EQ(table.item(0, 1)->text(), QStringLiteral("40")) << "put back";
        Type(table, 0, 1, "-3");
        Press(dialog, "checkConfigurations");
        EXPECT_NE(Problem(dialog).find("1 of 2"), std::string::npos) << Problem(dialog);
        EXPECT_EQ(table.item(1, 2)->text(), QStringLiteral("80 × 10 × 10 mm, 8 cm³"));
        EXPECT_NEAR(Volume(body), 8000.0, 1e-6) << "the model stays";
    });
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.Configurations().rows[0].parameters.at("width"), "40");
}

TEST_F(DesktopConfigurationTest, AFeatureCanBelongToSomeVersionsOnly) {
    MakeTwo();
    FeatureNode f;
    f.type = FeatureType::Chamfer;
    f.name = "Chamfer1";
    f.targetBodyId = body;
    f.targetEdgeIds = {session.ListEdges(body).front().id};
    f.parameters = {{"distance", 2.0}};
    const auto added = session.AddFeature(f);
    ASSERT_TRUE(added.ok) << added.error;
    Use([&](QDialog& dialog, QTableWidget& table) {
        auto* menu = dialog.findChild<QPushButton*>(QStringLiteral("configurationColumns"))->menu();
        emit menu->aboutToShow();
        for (auto* action : menu->actions()) {
            if (action->text() == QStringLiteral("Chamfer1")) {
                action->trigger();
                break;
            }
        }
        ASSERT_EQ(table.columnCount(), 4);
        EXPECT_EQ(table.item(1, 2)->checkState(), Qt::Checked);
        table.item(1, 2)->setCheckState(Qt::Unchecked);
        QApplication::processEvents();
        table.setCurrentCell(1, 0);
        Press(dialog, "useConfiguration");
    });
    EXPECT_TRUE(session.GetFeature(added.affectedFeatureIds.at(0))->suppressed);
    EXPECT_NEAR(Volume(body), 8000.0, 1e-6);
}

TEST_F(DesktopConfigurationTest, TheBrowserSwitches) {
    EXPECT_EQ(Row("Configurations: Small"), nullptr);
    MakeTwo();
    ASSERT_NE(Row("Configurations: Small"), nullptr);
    auto* row = Row("Large/wide");
    ASSERT_NE(row, nullptr);
    emit row->treeWidget()->itemDoubleClicked(row, 0);
    QApplication::processEvents();
    EXPECT_NEAR(Volume(body), 8000.0, 1e-6);
    EXPECT_NE(Row("Configurations: Large/wide"), nullptr);
}

TEST_F(DesktopConfigurationTest, ExportsOneFileForEachVersion) {
    MakeTwo();
    for (const char* ending : {"step", "stl", "3mf", "spark3d"}) {
        Use([&](QDialog& dialog, QTableWidget&) {
            PickFile(folder.path());
            auto* menu = dialog.findChild<QPushButton*>(QStringLiteral("exportConfigurations"))->menu();
            menu->findChild<QAction*>(QStringLiteral("export_") + QString::fromLatin1(ending))->trigger();
            EXPECT_EQ(Problem(dialog), "");
        });
        const QString written = QString::fromLatin1(ending) == QStringLiteral("spark3d") ? QStringLiteral("SPARK") : QString::fromLatin1(ending);
        const auto files = QDir(folder.path()).entryList({QStringLiteral("*.") + written}, QDir::Files | QDir::CaseSensitive);
        EXPECT_EQ(files, (QStringList{QStringLiteral("Part1 - Large_wide.") + written,
                                      QStringLiteral("Part1 - Small.") + written}));
    }
    ASSERT_TRUE(workspace.OpenFile(folder.filePath(QStringLiteral("Part1 - Large_wide.SPARK"))));
    EXPECT_NEAR(Volume(body), 8000.0, 1e-6);
    EXPECT_TRUE(session.Configurations().rows.empty());
}

TEST_F(DesktopConfigurationTest, AVersionHasItsOwnPartNumber) {
    MakeTwo();
    Use([&](QDialog& dialog, QTableWidget& table) {
        auto* menu = dialog.findChild<QPushButton*>(QStringLiteral("configurationColumns"))->menu();
        emit menu->aboutToShow();
        for (auto* action : menu->actions()) {
            if (action->text() == QStringLiteral("Properties")) {
                ASSERT_NE(action->menu(), nullptr);
                action->menu()->actions().front()->trigger();
                break;
            }
        }
        QApplication::processEvents();
        ASSERT_EQ(table.columnCount(), 4);
        EXPECT_EQ(table.horizontalHeaderItem(2)->text(), QStringLiteral("Part Number"));
        Type(table, 1, 2, "B-2");
        EXPECT_EQ(Problem(dialog), "");
    });
    ASSERT_TRUE(session.ActivateConfiguration("Large/wide").ok);
    EXPECT_EQ(spark3d::document::TextOf(spark3d::document::PropertiesOf(session), "Part Number"), "B-2");
}
