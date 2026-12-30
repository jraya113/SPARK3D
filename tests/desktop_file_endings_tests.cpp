// New files get the new endings, and files with the old ones get them when they are opened.
#include "desktop_test_fixture.hpp"

#include "file_dialogs.hpp"
#include "own_files.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/presentation_file.hpp"

#include <QDir>
#include <QFile>

namespace {

using spark3d::package::OwnFile;

class DesktopFileEndingsTest : public DesktopWorkspaceTest {
protected:
    QString Place(const char* name) const { return folder.filePath(QString::fromLatin1(name)); }
    bool Has(const char* name) const {
        return QDir(folder.path()).entryList(QDir::Files).contains(QString::fromLatin1(name));
    }

    void SaveAs(const char* name) {
        PickFile(Place(name));
        Run("file.save_as");
    }

    /// A box in a file as an older version named it. It is closed.
    void OldPart(const char* name, double width = 10) {
        Run("file.new");
        AddBox(width, 10, 10);
        ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), Place(name).toStdString()));
        Answer(QMessageBox::Discard);
        Run("file.close");
    }
};

} // namespace

TEST_F(DesktopFileEndingsTest, ANewFileGetsTheNewEnding) {
    AddBox(10, 10, 10);
    SaveAs("pin");
    EXPECT_TRUE(Has("pin.SPARK")) << status;
    SaveAs("bolt.spark3d");
    EXPECT_TRUE(Has("bolt.SPARK")) << status;
    EXPECT_FALSE(Has("bolt.spark3d"));
    SaveAs("nut.SPARKS"); // A part, whatever was typed
    EXPECT_TRUE(Has("nut.SPARK")) << status;
}

TEST_F(DesktopFileEndingsTest, AnOldPartIsRenamedWhenItIsOpened) {
    OldPart("pin.spark3d");
    ASSERT_TRUE(workspace.OpenInTab(Place("pin.spark3d"))) << status;
    EXPECT_TRUE(Has("pin.SPARK"));
    EXPECT_FALSE(Has("pin.spark3d"));
    EXPECT_NE(status.find("new ending"), std::string::npos) << status;
    EXPECT_FALSE(workspace.IsModified());
    // Saving goes into the renamed file.
    AddBox(10, 10, 10, {50, 0, 0});
    Run("file.save");
    EXPECT_FALSE(Has("pin.spark3d"));
    const auto saved = spark3d::document::LoadDocument(Place("pin.SPARK").toStdString());
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_EQ(saved.value.features.size(), 2u);
    // The old name, from a link on the desktop for example, still leads there.
    Run("file.close");
    ASSERT_TRUE(workspace.OpenInTab(Place("pin.spark3d"))) << status;
    EXPECT_EQ(session.ListBodies().size(), 2u);
}

TEST_F(DesktopFileEndingsTest, ARenameNeverReplacesAFile) {
    OldPart("pin.spark3d", 10);
    OldPart("pin.SPARK", 30);
    ASSERT_TRUE(workspace.OpenInTab(Place("pin.spark3d"))) << status;
    ASSERT_EQ(session.ListBodies().size(), 1u);
    EXPECT_NEAR(session.ListBodies()[0].volume, 1000.0, 1e-6);
    EXPECT_TRUE(Has("pin.spark3d"));
    EXPECT_NE(status.find("already"), std::string::npos) << status;
    const auto other = spark3d::document::LoadDocument(Place("pin.SPARK").toStdString());
    ASSERT_TRUE(other);
    EXPECT_EQ(other.value.features.front().parameters.at(spark3d::document::param::kDx), 30.0);
}

TEST_F(DesktopFileEndingsTest, APartIsNotRenamedBesideAnAssemblyOfTheSameName) {
    OldPart("frame.spark3d", 10);
    OldPart("frame.SPARKS", 30); // Only its name matters here.
    ASSERT_TRUE(workspace.OpenInTab(Place("frame.spark3d"))) << status;
    EXPECT_NEAR(session.ListBodies().at(0).volume, 1000.0, 1e-6);
    EXPECT_TRUE(Has("frame.spark3d")) << "files that ask for the old name could mean either";
    EXPECT_FALSE(Has("frame.SPARK"));
    EXPECT_NE(status.find("frame.SPARKS already"), std::string::npos) << status;
}

TEST_F(DesktopFileEndingsTest, AReadOnlyFileOpensAndKeepsItsName) {
    OldPart("pin.spark3d");
    QFile::setPermissions(Place("pin.spark3d"), QFile::ReadOwner);
    if (QFileInfo(Place("pin.spark3d")).isWritable()) {
        GTEST_SKIP() << "this user may write everywhere";
    }
    ASSERT_TRUE(workspace.OpenInTab(Place("pin.spark3d"))) << status;
    EXPECT_TRUE(Has("pin.spark3d"));
    EXPECT_EQ(session.ListBodies().size(), 1u);
}

#ifdef SPARK3D_PDM_SERVER_PROGRAM
TEST_F(DesktopFileEndingsTest, AFileOfAVaultKeepsItsName) {
    OldPart("pin.spark3d");
    OldPart("mine.spark3d");
    QFile index(Place(".spark3d-pdm.json"));
    ASSERT_TRUE(index.open(QIODevice::WriteOnly));
    index.write(R"({"name": "Shop", "files": {"7": {"path": "pin.spark3d", "checkedOut": true}}})");
    index.close();
    ASSERT_TRUE(workspace.OpenInTab(Place("pin.spark3d"))) << status;
    EXPECT_TRUE(Has("pin.spark3d")) << "the vault knows it by this name";
    ASSERT_TRUE(workspace.OpenInTab(Place("mine.spark3d"))) << status;
    EXPECT_TRUE(Has("mine.SPARK")) << "only lies beside it";
}
#endif

TEST_F(DesktopFileEndingsTest, AnOldPresentationIsRenamedAndFindsItsModel) {
    const auto model = Place("press.SPARK");
    AddBox(10, 10, 10);
    SaveAs("press.SPARK");
    ASSERT_TRUE(Has("press.SPARK")) << status;
    PickFile(Place("press.SPARKP"));
    Click(QStringLiteral("savePresentationButton"));
    ASSERT_TRUE(Has("press.SPARKP")) << status;
    Run("file.close");
    Run("file.close");
    // As an older version left them
    auto show = spark3d::document::LoadPresentation(Place("press.SPARKP").toStdString());
    ASSERT_TRUE(show) << show.error;
    const auto oldModel = Place("press.spark3d");
    show.value.model = oldModel.toStdString();
    ASSERT_TRUE(spark3d::document::SavePresentation(show.value, Place("press.spark3dshow").toStdString()));
    ASSERT_TRUE(QFile::remove(Place("press.SPARKP")));
    ASSERT_TRUE(QFile::rename(model, oldModel));

    ASSERT_TRUE(workspace.OpenInTab(oldModel)) << status;
    ASSERT_TRUE(Has("press.SPARK"));
    ASSERT_TRUE(workspace.OpenInTab(Place("press.spark3dshow"))) << status;
    EXPECT_TRUE(Has("press.SPARKP"));
    EXPECT_FALSE(Has("press.spark3dshow"));
    EXPECT_EQ(session.ListBodies().size(), 1u) << status;
}

TEST_F(DesktopFileEndingsTest, NamesForNewFiles) {
    using spark3d::ui::desktop::WithEndingOfNew;
    EXPECT_EQ(WithEndingOfNew("a", OwnFile::Part), "a.SPARK");
    EXPECT_EQ(WithEndingOfNew("a.spark3d", OwnFile::Assembly), "a.SPARKS");
    EXPECT_EQ(WithEndingOfNew("a.SPARK", OwnFile::Drawing), "a.SPARKD");
    EXPECT_EQ(WithEndingOfNew("rev 1.2", OwnFile::Presentation), "rev 1.2.SPARKP");
}

// Android gives a file in Downloads an address like content://.../document/15, and Qt would make 15.SPARK of it.
TEST_F(DesktopFileEndingsTest, NoEndingIsAddedToTheAddressOfAFile) {
    spark3d::ui::desktop::files::Dialog dialog(&workspace, QStringLiteral("Save"), folder.path(), QString());
    dialog.SetEnding(QStringLiteral("SPARK"), true);
    EXPECT_TRUE(dialog.defaultSuffix().isEmpty());
    dialog.SetEnding(QStringLiteral("SPARK"), false);
    EXPECT_EQ(dialog.defaultSuffix(), QStringLiteral("SPARK"));
}

// Android has no type for .dxf and would gray such files out.
TEST_F(DesktopFileEndingsTest, AndroidOffersAllFilesToOpen) {
    using spark3d::ui::desktop::files::FilterToOpen;
    const QString filter = QStringLiteral("2D drawings (*.dxf *.svg *.pdf)");
    EXPECT_TRUE(FilterToOpen(filter, true).isEmpty());
    EXPECT_EQ(FilterToOpen(filter, false), filter);
}
