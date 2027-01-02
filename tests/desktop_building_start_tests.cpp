// A building in a document of its own, and the way to the other programs of the family.
#include "building_controller.hpp"
#include "desktop_test_fixture.hpp"
#include "settings.hpp"
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim_engines/building_files.hpp"
#include "spark3d/ui/desktop/open_handover.hpp"
#include "spark3d/ui/shell/program_setup.hpp"
#include "spark_programs.hpp"

#include <QTabWidget>

#include <filesystem>
#include <memory>
#include <utility>
#include <vector>

namespace {

namespace shell = spark3d::ui::shell;
using spark3d::bim::IfcDocument;
using spark3d::ui::desktop::BuildingController;
using spark3d::ui::programs::Program;

class DesktopBuildingStartTest : public DesktopWorkspaceTest {
protected:
    DesktopBuildingStartTest() {
        Controller().SetStarter([this](const QString& program, const QString& file) {
            started.emplace_back(program, file);
            return true;
        });
    }
    ~DesktopBuildingStartTest() override {
        for (const char* key : {"vaultApp/sparkBuildProgram", "vaultApp/instructorProgram"}) {
            spark3d::ui::desktop::Settings().remove(QString::fromLatin1(key));
        }
    }

    BuildingController& Controller() { return *BuildingController::Of(workspace); }
    std::size_t Parts() const {
        const auto read = IfcDocument::ParseIfc4(session.Record(spark3d::bim::kBuildingRecord));
        return read ? read.value.Elements().size() : 0;
    }
    /// A file that stands for an installed program
    QString Install(Program program) {
        const QString path = folder.filePath(spark3d::ui::programs::FileNamesOf(program).front());
        QFile file(path);
        EXPECT_TRUE(file.open(QIODevice::WriteOnly));
        file.setPermissions(file.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
        spark3d::ui::programs::RememberProgram(program, path);
        return path;
    }
    void SaveAs(const QString& path) {
        PickFile(path);
        Run("file.save_as");
        ASSERT_TRUE(QFile::exists(path)) << status;
    }
    void MakeBuilding() {
        ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", 1}});
        ASSERT_GT(Parts(), 0U);
    }

    QTemporaryDir folder;
    std::vector<std::pair<QString, QString>> started;
};

TEST_F(DesktopBuildingStartTest, AnIfcFileOpensAsADocument) {
    MakeBuilding();
    const auto parts = Parts();
    const QString file = folder.filePath(QStringLiteral("House.ifc"));
    const auto building = IfcDocument::ParseIfc4(session.Record(spark3d::bim::kBuildingRecord));
    ASSERT_TRUE(spark3d::bim_engines::SaveBuilding(building.value, std::filesystem::path(file.toStdU16String())));
    AddBox(10, 10, 10);
    workspace.MarkSaved();

    ASSERT_TRUE(workspace.OpenFile(file)) << status;
    EXPECT_EQ(Parts(), parts);
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_NE(title.find("House"), std::string::npos) << title;
    const auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    EXPECT_EQ(ribbon->currentIndex(), Controller().Index());
}

TEST_F(DesktopBuildingStartTest, ADamagedIfcFileIsRefused) {
    const QString file = folder.filePath(QStringLiteral("Broken.ifc"));
    QFile broken(file);
    ASSERT_TRUE(broken.open(QIODevice::WriteOnly));
    broken.write("ISO-10303-21;\nno building");
    broken.close();
    EXPECT_FALSE(workspace.OpenFile(file));
    EXPECT_NE(status.find("Broken.ifc"), std::string::npos) << status;
    EXPECT_EQ(Parts(), 0U);
}

TEST_F(DesktopBuildingStartTest, TheDocumentOpensInTheOtherProgram) {
    MakeBuilding();
    const QString file = folder.filePath(QStringLiteral("House.SPARK"));
    ASSERT_NO_FATAL_FAILURE(SaveAs(file));
    const QString program = Install(Program::SparkBuild);
    Click(QStringLiteral("openInOtherButton"));
    EXPECT_EQ(started, (decltype(started){{program, file}})) << status;
}

TEST_F(DesktopBuildingStartTest, InstructorGetsAStepFileBesideTheDocument) {
    MakeBuilding();
    ASSERT_NO_FATAL_FAILURE(SaveAs(folder.filePath(QStringLiteral("House.SPARK"))));
    const QString program = Install(Program::Instructor);
    Click(QStringLiteral("openBuildingInInstructorButton"));
    const QString step = folder.filePath(QStringLiteral("House.step"));
    EXPECT_EQ(started, (decltype(started){{program, step}})) << status;
    EXPECT_GT(QFileInfo(step).size(), 1000);
}

/// The main window of a program for buildings
TEST(BuildingProgramTest, TheBuildingTabComesFirst) {
    shell::SetProgramSetup({.name = "House Maker", .buildingsFirst = true, .offersUpdates = false});
    {
        DocumentSession session;
        DesktopWorkspace workspace(session);
        const auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        ASSERT_NE(ribbon, nullptr);
        EXPECT_EQ(BuildingController::Of(workspace)->Index(), 0);
        EXPECT_TRUE(ribbon->isTabVisible(0));
        EXPECT_EQ(ribbon->currentIndex(), 0);
        EXPECT_EQ(workspace.findChild<QToolButton*>(QStringLiteral("openInOtherButton"))->text().simplified(), QStringLiteral("Open in Spark Designer"));
        EXPECT_EQ(workspace.findChild<QAction*>(QStringLiteral("updatesAction")), nullptr);
    }
    shell::SetProgramSetup({});
}

TEST(OpenHandoverTest, EachProgramListensAtAPlaceOfItsOwn) {
    using spark3d::ui::desktop::OpenPlace;
    EXPECT_NE(OpenPlace(QStringLiteral("/opt/spark-build/bin/SparkBuild")), OpenPlace(QStringLiteral("/opt/spark-designer/bin/SparkDesigner")));
    EXPECT_EQ(OpenPlace(QStringLiteral("/usr/bin/spark-designer")), OpenPlace(QStringLiteral("/opt/spark-designer/bin/SparkDesigner")));
}

} // namespace
