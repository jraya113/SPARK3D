// The page Parts of the Parameters window, and parts that are open beside their assembly.
#include "desktop_test_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/part_parameters.hpp"

#include <QTabWidget>

#include <filesystem>

namespace {

namespace fs = std::filesystem;
using namespace spark3d::document;

class DesktopPartParameterTest : public DesktopWorkspaceTest {
protected:
    [[nodiscard]] QString File(const char* name) const { return folder.filePath(QString::fromLatin1(name) + QStringLiteral(".SPARK")); }

    /// A box whose width is a parameter
    void SavePart(const char* name, const std::string& width) {
        DocumentSession part;
        FeatureNode box;
        box.type = FeatureType::Box;
        box.parameters = {{"dx", 10}, {"dy", 10}, {"dz", 10}};
        ASSERT_TRUE(part.AddFeature(box).ok);
        ASSERT_TRUE(part.SetGlobalParameter("width", width).ok);
        ASSERT_TRUE(part.ChangeParameters({{}, {}, {{part.ListFeatures().front().id, "dx", "width"}}}).ok);
        const auto saved = SaveDocument(part.ExportState(), File(name).toStdString());
        ASSERT_TRUE(saved) << saved.error;
    }
    /// The assembly Whole with Box, 20 wide, and Plate, 60 wide
    void MakeAssembly() {
        SavePart("Box", "20");
        SavePart("Plate", "60");
        for (const char* name : {"Box", "Plate"}) {
            FeatureNode placed;
            placed.type = FeatureType::Component;
            placed.componentFile = ComponentFileName(fs::path(File(name).toStdString()));
            placed.component = ComponentLibrary().Load(placed.componentFile);
            const auto result = session.AddFeature(placed);
            ASSERT_TRUE(result.ok) << result.error;
        }
        Run("asm.update"); // From here on, the workspace has read the parts itself.
        PickFile(File("Whole"));
        Run("file.save_as");
        ASSERT_TRUE(fs::exists(File("Whole").toStdString())) << Error();
    }

    void UsePage(const std::function<void(QDialog&, QTableWidget&)>& act) {
        bool done = false;
        QTimer::singleShot(0, &workspace, [&]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            auto* page = dialog->findChild<QTableWidget*>(QStringLiteral("partParameterTable"));
            ASSERT_NE(page, nullptr);
            act(*dialog, *page);
            dialog->accept();
            done = true;
        });
        Run("doc.parameters");
        EXPECT_TRUE(done);
    }
    static int Row(const QTableWidget& page, const QString& name) {
        for (int row = 0; row < page.rowCount(); ++row) {
            if (page.item(row, 0)->text() == name) {
                return row;
            }
        }
        ADD_FAILURE() << "no row " << name.toStdString();
        return 0;
    }
    void Type(const QString& name, const QString& formula) {
        UsePage([&](QDialog&, QTableWidget& page) {
            page.item(Row(page, name), 1)->setText(formula);
            QCoreApplication::processEvents();
        });
    }
    [[nodiscard]] double Width(std::size_t body) const { return session.ListBodies().at(body).bounds.SizeX(); }
    [[nodiscard]] QToolButton* Bolt() { return workspace.findChild<QToolButton*>(QStringLiteral("localUpdateButton")); }
    static std::string WidthInFile(const QString& file) {
        const auto state = LoadDocument(file.toStdString());
        EXPECT_TRUE(state) << state.error;
        DocumentSession part;
        EXPECT_TRUE(part.LoadState(state.value).ok);
        return std::to_string(static_cast<int>(std::lround(part.ListBodies().front().bounds.SizeX())));
    }
};

} // namespace

TEST_F(DesktopPartParameterTest, ThePageShowsTheParametersOfAllParts) {
    MakeAssembly();
    UsePage([&](QDialog& dialog, QTableWidget& page) {
        EXPECT_EQ(page.item(Row(page, QStringLiteral("Box_width")), 1)->text(), QStringLiteral("20"));
        EXPECT_EQ(page.item(Row(page, QStringLiteral("Plate_width")), 3)->text(), QStringLiteral("Plate"));
        dialog.findChild<QLineEdit*>(QStringLiteral("parameterSearch"))->setText(QStringLiteral("plate_w"));
        EXPECT_TRUE(page.isRowHidden(Row(page, QStringLiteral("Box_width"))));
        EXPECT_FALSE(page.isRowHidden(Row(page, QStringLiteral("Plate_width"))));
    });
}

TEST_F(DesktopPartParameterTest, APartWithoutPartsHasNoSuchPage) {
    Click(QStringLiteral("boxButton"));
    QTimer::singleShot(0, &workspace, [&]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        EXPECT_EQ(dialog->findChild<QTableWidget*>(QStringLiteral("partParameterTable")), nullptr);
        dialog->accept();
    });
    Click(QStringLiteral("parametersButton"));
}

TEST_F(DesktopPartParameterTest, AFormulaDrivesAPartAndIsSavedWithTheAssembly) {
    MakeAssembly();
    Type(QStringLiteral("Box_width"), QStringLiteral("Plate_width / 2"));
    EXPECT_NEAR(Width(0), 30.0, 1e-6) << Error();
    EXPECT_EQ(WidthInFile(File("Box")), "20") << "the file changes when the assembly is saved";
    Type(QStringLiteral("Plate_width"), QStringLiteral("80"));
    EXPECT_NEAR(Width(0), 40.0, 1e-6) << Error();
    Run("file.save");
    EXPECT_EQ(WidthInFile(File("Box")), "40");
    EXPECT_EQ(WidthInFile(File("Plate")), "80");
    QTest::qWait(300);
    EXPECT_FALSE(Bolt()->isEnabled()) << "the assembly has what it saved";
    EXPECT_EQ(ReadPartDrivers(session).size(), 1u);
}

TEST_F(DesktopPartParameterTest, ACircleIsRefused) {
    MakeAssembly();
    Type(QStringLiteral("Box_width"), QStringLiteral("Plate_width / 2"));
    UsePage([&](QDialog& dialog, QTableWidget& page) {
        page.item(Row(page, QStringLiteral("Plate_width")), 1)->setText(QStringLiteral("Box_width * 3"));
        QCoreApplication::processEvents();
        EXPECT_NE(dialog.findChild<QLabel*>(QStringLiteral("parameterProblem"))->text(), QString());
    });
    EXPECT_NEAR(Width(1), 60.0, 1e-6);
}

TEST_F(DesktopPartParameterTest, APartInAnotherTabChangesThereAndIsNotReadTwice) {
    MakeAssembly();
    ASSERT_TRUE(workspace.OpenInTab(File("Box"))) << status;
    ASSERT_TRUE(workspace.OpenInTab(File("Whole"))) << status;
    Type(QStringLiteral("Box_width"), QStringLiteral("35"));
    EXPECT_NEAR(Width(0), 35.0, 1e-6) << Error();
    ASSERT_TRUE(workspace.OpenInTab(File("Box"))) << status;
    EXPECT_NEAR(Width(0), 35.0, 1e-6) << "the tab has the same part";
    EXPECT_EQ(WidthInFile(File("Box")), "20");
    ASSERT_TRUE(workspace.OpenInTab(File("Whole"))) << status;
    Answer(QMessageBox::Yes);
    Run("file.save");
    EXPECT_EQ(WidthInFile(File("Box")), "35");
}

TEST_F(DesktopPartParameterTest, UnsavedChangesOfATabWaitForLocalUpdate) {
    MakeAssembly();
    ASSERT_TRUE(workspace.OpenInTab(File("Box"))) << status;
    ASSERT_TRUE(session.SetGlobalParameter("width", "25").ok);
    emit workspace.DocumentMutated();
    ASSERT_TRUE(workspace.OpenInTab(File("Whole"))) << status;
    ASSERT_TRUE(QTest::qWaitFor([&]() { return Bolt()->isEnabled(); }, 5000));
    EXPECT_NEAR(Width(0), 20.0, 1e-6);
    Bolt()->click();
    EXPECT_NEAR(Width(0), 25.0, 1e-6) << Error();
    EXPECT_EQ(WidthInFile(File("Box")), "20");

    // Only looking at the part changes nothing.
    ASSERT_TRUE(workspace.OpenInTab(File("Box"))) << status;
    ASSERT_TRUE(workspace.OpenInTab(File("Whole"))) << status;
    QTest::qWait(300);
    EXPECT_FALSE(Bolt()->isEnabled());
}

TEST_F(DesktopPartParameterTest, ACancelledCommandMakesNothingOutOfDate) {
    MakeAssembly();
    ASSERT_TRUE(workspace.OpenInTab(File("Box"))) << status;
    QTimer::singleShot(0, &workspace, []() {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    Click(QStringLiteral("parametersButton"));
    ASSERT_TRUE(workspace.OpenInTab(File("Whole"))) << status;
    QTest::qWait(300);
    EXPECT_FALSE(Bolt()->isEnabled());
}

TEST_F(DesktopPartParameterTest, APartThatWasChangedHereOpensAsItIsNow) {
    MakeAssembly();
    Type(QStringLiteral("Box_width"), QStringLiteral("45"));
    ASSERT_TRUE(workspace.OpenInTab(File("Box"))) << status;
    EXPECT_NEAR(Width(0), 45.0, 1e-6);
    Run("file.save");
    ASSERT_TRUE(workspace.OpenInTab(File("Whole"))) << status;
    QTest::qWait(300);
    EXPECT_FALSE(Bolt()->isEnabled()) << "the saved part is the one that the assembly shows";
}

TEST_F(DesktopPartParameterTest, SavingAsksBeforeItUndoesWhatAnotherProgramChanged) {
    MakeAssembly();
    Type(QStringLiteral("Box_width"), QStringLiteral("45"));
    SavePart("Box", "33"); // As another program does
    const auto answer = [&](QMessageBox::ButtonRole role) {
        QTimer::singleShot(200, &workspace, [role]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            ASSERT_NE(box, nullptr);
            EXPECT_EQ(box->objectName(), QStringLiteral("diskChangesGuard"));
            for (auto* button : box->buttons()) {
                if (box->buttonRole(button) == role) {
                    button->click();
                    return;
                }
            }
        });
    };
    answer(QMessageBox::RejectRole);
    Run("file.save");
    EXPECT_EQ(WidthInFile(File("Box")), "33");
    answer(QMessageBox::DestructiveRole);
    Run("file.save");
    EXPECT_EQ(WidthInFile(File("Box")), "45");
}

TEST_F(DesktopPartParameterTest, ASizeThatThePartRefusesIsNotKept) {
    MakeAssembly();
    for (const char* formula : {"0 - Plate_width", "-5"}) {
        UsePage([&](QDialog& dialog, QTableWidget& page) {
            page.item(Row(page, QStringLiteral("Box_width")), 1)->setText(QString::fromLatin1(formula));
            QCoreApplication::processEvents();
            EXPECT_TRUE(dialog.findChild<QLabel*>(QStringLiteral("parameterProblem"))->text().contains(QStringLiteral("Box cannot have this size")));
            EXPECT_EQ(page.item(Row(page, QStringLiteral("Box_width")), 1)->text(), QStringLiteral("20"));
        });
        EXPECT_TRUE(ReadPartDrivers(session).empty()) << formula;
    }
    Type(QStringLiteral("Box_width"), QStringLiteral("Plate_width / 2"));
    EXPECT_NEAR(Width(0), 30.0, 1e-6) << Error();
}

TEST_F(DesktopPartParameterTest, OpeningTellsWhichSizesAPartDoesNotHave) {
    MakeAssembly();
    Type(QStringLiteral("Box_width"), QStringLiteral("Plate_width / 2"));
    const auto drivers = ReadPartDrivers(session);
    Type(QStringLiteral("Box_width"), QStringLiteral("20"));
    Run("file.save");
    ComponentLibrary library;
    ASSERT_TRUE(WritePartDrivers(session, library, drivers).ok); // As versions before could save it
    ASSERT_TRUE(SaveDocument(session.ExportState(), File("Other").toStdString()));
    ASSERT_TRUE(workspace.OpenInTab(File("Other"))) << status;
    EXPECT_TRUE(QTest::qWaitFor([&]() { return (status + Error()).find("Box_width") != std::string::npos; }, 5000)) << status << Error();
}
