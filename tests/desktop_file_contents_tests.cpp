// One file that holds parts, assemblies, drawings and presentations
#include "desktop_test_fixture.hpp"
#include "picked_file.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/file_contents.hpp"
#include "spark3d/document/project_properties.hpp"

#include <QInputDialog>
#include <QListWidget>
#include <QPushButton>
#include <QStandardPaths>

namespace {

using spark3d::package::Kind;

class DesktopFileContentsTest : public DesktopWorkspaceTest {
protected:
    [[nodiscard]] QString At(const char* name) const { return folder.filePath(QString::fromLatin1(name)); }
    static bool IsThere(const QString& document) { return spark3d::package::IsThere(document.toStdString()); }

    void SaveAs(const QString& file) {
        PickFile(file);
        Run("file.save_as");
        ASSERT_TRUE(QFile::exists(file)) << status;
    }

    void SavePart(const char* name, double width) {
        Run("file.new");
        AddBox(width, 10, 10);
        SaveAs(At(name));
        Click(QStringLiteral("closeAction"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    /// Places a part as the Place button does. Without a file, it is the document `row` of the shown file. `button` answers
    /// the question whether to copy or to link.
    void Place(const QString& file, const QString& button = {}, bool always = false, int row = 0) {
        QTimer answers;
        QObject::connect(&answers, &QTimer::timeout, &workspace, [&]() {
            auto* open = QApplication::activeModalWidget();
            if (auto* files = qobject_cast<QFileDialog*>(open)) {
                NameFile(*files, file);
                static_cast<QDialog*>(files)->accept();
            } else if (auto* box = qobject_cast<QMessageBox*>(open); box && box->objectName() == QStringLiteral("copyOrLink")) {
                ASSERT_FALSE(button.isEmpty()) << "this was not to be asked";
                box->checkBox()->setChecked(always);
                box->findChild<QPushButton*>(button)->click();
            } else if (open && open->objectName() == QStringLiteral("chooseDocument")) {
                ChooseDocument(*qobject_cast<QDialog*>(open), file.isEmpty(), row);
            } else if (auto* panel = OpenPanel()) {
                answers.stop();
                Accept(*panel);
            }
        });
        answers.start(10);
        Run("asm.place");
    }

    static void ChooseDocument(QDialog& dialog, bool fromThisFile, int row) {
        if (!fromThisFile) {
            dialog.findChild<QPushButton*>(QStringLiteral("chooseOtherFile"))->click();
            return;
        }
        auto* list = dialog.findChild<QListWidget*>(QStringLiteral("documentsInFile"));
        EXPECT_EQ(list->count(), 2) << "the assembly itself is not offered";
        list->setCurrentRow(row);
        dialog.accept();
    }

    void UseWindow(const std::function<void(QDialog&)>& use) {
        bool wasThere = false;
        QTimer::singleShot(0, [&]() {
            auto* window = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(window, nullptr) << status;
            ASSERT_EQ(window->objectName(), QStringLiteral("fileContentsWindow"));
            wasThere = true;
            use(*window);
            window->reject();
        });
        Click(QStringLiteral("fileContentsAction"));
        EXPECT_TRUE(wasThere) << Error();
    }

    static QTableWidget& Table(QDialog& window) { return *window.findChild<QTableWidget*>(QStringLiteral("fileContentsTable")); }
    static std::string Note(QDialog& window) { return window.findChild<QLabel*>(QStringLiteral("fileContentsNote"))->text().toStdString(); }

    static void Choose(QDialog& window, const QString& name) {
        auto& table = Table(window);
        for (int row = 0; row < table.rowCount(); ++row) {
            if (table.item(row, 0)->text() == name) {
                table.selectRow(row);
                return;
            }
        }
        FAIL() << name.toStdString();
    }

    /// An assembly in pump.SPARK with the parts "shaft" and "cover" in the same file
    void MakePump() {
        SavePart("shaft.SPARK", 20);
        SavePart("cover.SPARK", 30);
        PlaceParts(kCopy);
        Run("file.new");
        SaveAs(At("pump.SPARK"));
        Place(At("shaft.SPARK"));
        Place(At("cover.SPARK"));
        ASSERT_EQ(session.ListBodies().size(), 2U) << Error();
        Run("file.save");
        ASSERT_TRUE(QFile::remove(At("shaft.SPARK")));
        ASSERT_TRUE(QFile::remove(At("cover.SPARK")));
    }

    double SavedVolume(const QString& file) {
        const auto state = spark3d::document::LoadDocument(spark3d::document::ComponentPath(file.toStdString()));
        DocumentSession opened;
        if (!state || !opened.LoadState(state.value).ok) {
            return -1.0;
        }
        double sum = 0.0;
        for (const auto& body : opened.ListBodies()) {
            sum += body.volume;
        }
        return sum;
    }
};

} // namespace

TEST_F(DesktopFileContentsTest, OneFileHoldsTheAssemblyAndItsParts) {
    MakePump();
    EXPECT_NEAR(SavedVolume(At("pump.SPARK")), 5000.0, 1e-6) << "the files of the parts are gone";

    // The parts are the originals, with all their steps.
    ASSERT_TRUE(workspace.OpenInTab(At("pump.SPARK/parts/shaft.SPARK"))) << Error();
    EXPECT_EQ(title, "shaft (in pump)");
    auto box = session.ListFeatures().at(0);
    box.parameters["dx"] = 50.0;
    ASSERT_TRUE(session.UpdateFeature(box).ok);
    Run("file.save");
    ASSERT_TRUE(workspace.OpenInTab(At("pump.SPARK")));
    double sum = 0.0;
    for (const auto& body : session.ListBodies()) {
        sum += body.volume;
    }
    EXPECT_NEAR(sum, 8000.0, 1e-6) << "the assembly takes the change over by itself";
}

TEST_F(DesktopFileContentsTest, TheUserChoosesBetweenACopyAndALink) {
    SavePart("shaft.SPARK", 20);
    PlaceParts(kAsk);
    Run("file.new");
    SaveAs(At("pump.SPARK"));
    Place(At("shaft.SPARK"), QStringLiteral("placeLink"));
    ASSERT_EQ(session.ListFeatures().size(), 1U) << Error();
    EXPECT_EQ(QFileInfo(QString::fromStdString(session.ListFeatures()[0].componentFile)), QFileInfo(At("shaft.SPARK")));
    Place(At("shaft.SPARK"), QStringLiteral("placeCopy"), true);
    ASSERT_EQ(session.ListFeatures().size(), 2U) << Error();
    EXPECT_TRUE(session.ListFeatures()[1].componentFile.ends_with("pump.SPARK/parts/shaft.SPARK")) << session.ListFeatures()[1].componentFile;
    Run("file.save");
    // Not asked again
    Run("file.new");
    SaveAs(At("other.SPARK"));
    Place(At("shaft.SPARK"));
    ASSERT_EQ(session.ListFeatures().size(), 1U) << Error();
    EXPECT_TRUE(IsThere(At("other.SPARK/parts/shaft.SPARK")));
}

TEST_F(DesktopFileContentsTest, APartOfTheFileIsPlacedAgain) {
    MakePump();
    Place({}, {}, false, 1); // The cover and the shaft are offered.
    ASSERT_EQ(session.ListFeatures().size(), 3U) << Error();
    EXPECT_EQ(session.ListFeatures()[2].componentFile, session.ListFeatures()[0].componentFile);
}

TEST_F(DesktopFileContentsTest, TheWindowListsAndChangesWhatIsInTheFile) {
    MakePump();
    Click(QStringLiteral("savePresentationButton"));
    ASSERT_TRUE(workspace.OpenInTab(At("pump.SPARK")));
    UseWindow([&](QDialog& window) {
        auto& table = Table(window);
        ASSERT_EQ(table.rowCount(), 4);
        EXPECT_EQ(table.item(0, 0)->text(), QStringLiteral("pump"));
        EXPECT_EQ(table.item(0, 1)->text(), QStringLiteral("Assembly"));
        EXPECT_EQ(table.item(1, 0)->text(), QStringLiteral("cover"));
        EXPECT_EQ(table.item(1, 3)->text(), QStringLiteral("pump"));
        EXPECT_EQ(table.item(3, 1)->text(), QStringLiteral("Presentation"));

        Choose(window, QStringLiteral("cover"));
        QTimer::singleShot(0, []() {
            auto* ask = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(ask, nullptr);
            ask->setTextValue(QStringLiteral("lid"));
            ask->accept();
        });
        window.findChild<QPushButton*>(QStringLiteral("renameContained"))->click();
        EXPECT_FALSE(table.findItems(QStringLiteral("lid"), Qt::MatchExactly).isEmpty()) << Note(window);

        Choose(window, QStringLiteral("lid")); // It is in use, so there is no question to answer.
        window.findChild<QPushButton*>(QStringLiteral("deleteContained"))->click();
        EXPECT_NE(Note(window).find("used by pump"), std::string::npos) << Note(window);
    });
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_TRUE(session.ListFeatures()[1].componentFile.ends_with("/parts/lid.SPARK")) << "the open assembly follows";
    EXPECT_EQ(session.ListFeatures()[1].name, "lid:1");
    EXPECT_EQ(session.ListBodies()[1].name, "lid:1");
    EXPECT_NE(Row("lid:1"), nullptr) << "and so does its tree";
    EXPECT_NEAR(SavedVolume(At("pump.SPARK")), 5000.0, 1e-6);
}

TEST_F(DesktopFileContentsTest, ASharedPartGetsItsOwnFile) {
    MakePump();
    UseWindow([&](QDialog& window) {
        Choose(window, QStringLiteral("shaft"));
        QTimer::singleShot(0, [this]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            Answer(QMessageBox::Yes);
            NameFile(*dialog, At("common shaft.SPARK"));
            static_cast<QDialog*>(dialog)->accept();
        });
        window.findChild<QPushButton*>(QStringLiteral("exportContained"))->click();
        EXPECT_EQ(Table(window).rowCount(), 2) << Note(window);
        EXPECT_EQ(Table(window).item(0, 4)->text(), QStringLiteral("common shaft.SPARK"));
    });
    EXPECT_EQ(QFileInfo(QString::fromStdString(session.ListFeatures()[0].componentFile)), QFileInfo(At("common shaft.SPARK")));
    UseWindow([&](QDialog& window) {
        window.findChild<QPushButton*>(QStringLiteral("packLinks"))->click();
        EXPECT_EQ(Table(window).rowCount(), 3) << Note(window);
    });
    ASSERT_TRUE(QFile::remove(At("common shaft.SPARK")));
    EXPECT_NEAR(SavedVolume(At("pump.SPARK")), 5000.0, 1e-6);
}

TEST_F(DesktopFileContentsTest, SaveAsTakesTheWholeFileAlong) {
    MakePump();
    SaveAs(At("copy.SPARK"));
    EXPECT_EQ(title, "copy") << Error();
    for (const auto& f : session.ListFeatures()) {
        EXPECT_NE(f.componentFile.find("copy.SPARK/parts/"), std::string::npos) << f.componentFile;
    }
    ASSERT_TRUE(QFile::remove(At("pump.SPARK")));
    EXPECT_NEAR(SavedVolume(At("copy.SPARK")), 5000.0, 1e-6);
    EXPECT_EQ(spark3d::package::DocumentsIn(At("copy.SPARK").toStdString()).size(), 3U) << "nothing is there twice";

    // A part of the file becomes a file.
    ASSERT_TRUE(workspace.OpenInTab(At("copy.SPARK/parts/shaft.SPARK")));
    SaveAs(At("shaft alone.SPARK"));
    EXPECT_EQ(title, "shaft alone") << Error();
    EXPECT_EQ(spark3d::package::DocumentsIn(At("shaft alone.SPARK").toStdString()).size(), 1U);

    // A plain part in the place of a file with several leaves nothing of it.
    Click(QStringLiteral("closeAction"));
    Click(QStringLiteral("closeAction"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    ASSERT_TRUE(workspace.OpenInTab(At("shaft alone.SPARK")));
    Answer(QMessageBox::Yes); // The file window asks before it replaces.
    PickFile(At("copy.SPARK"));
    Run("file.save_as");
    EXPECT_EQ(spark3d::package::DocumentsIn(At("copy.SPARK").toStdString()).size(), 1U) << Error();
}

TEST_F(DesktopFileContentsTest, ATabletKeepsThePartsInAPickedFile) {
    using namespace spark3d;
    MakePump();
    const QString file = At("pump.SPARK");
    // A tablet opens and saves a copy, and brings that back.
    document::ComponentLibrary library;
    DocumentSession other;
    {
        const ui::desktop::PickedFile picked(file, false);
        const auto state = document::LoadDocument(picked.ReadablePath().toStdString(), &library);
        ASSERT_TRUE(state) << state.error;
        ASSERT_TRUE(other.LoadState(state.value).ok);
    }
    const auto saved = ui::desktop::WritePickedFile(
        file, [&](const std::filesystem::path& path) { return document::SaveDocument(other.ExportState(), path); }, false);
    ASSERT_TRUE(saved) << saved.error;
    const auto contents = document::ListContents(file.toStdString());
    ASSERT_TRUE(contents) << contents.error;
    ASSERT_GE(contents.value.size(), 2U);
    EXPECT_TRUE(contents.value.front().links.empty()) << contents.value.front().links.front();
    EXPECT_EQ(contents.value.back().usedBy.size(), 1U) << "the assembly still uses the part in its file";
    EXPECT_NEAR(SavedVolume(file), 5000.0, 1e-6);
}

TEST_F(DesktopFileContentsTest, APartPickedOnATabletStaysInTheAssembly) {
    using namespace spark3d;
    QStandardPaths::setTestModeEnabled(true);
    SavePart("shaft.SPARK", 20);
    const auto linked = ui::desktop::FileToLink(At("shaft.SPARK"), false);
    ASSERT_TRUE(linked) << linked.error;
    PlaceParts(kAsk);
    Run("file.new");
    Place(linked.value, QStringLiteral("placeLink"));
    ASSERT_EQ(session.ListBodies().size(), 1U) << Error();

    const QString file = At("pump.SPARK");
    const auto saved = ui::desktop::WritePickedFile(
        file, [&](const std::filesystem::path& path) { return document::SaveDocument(session.ExportState(), path, document::LinkedCopies::Keep); }, false);
    ASSERT_TRUE(saved) << saved.error;
    // The same as on another device
    ASSERT_TRUE(QDir(QFileInfo(linked.value).path()).removeRecursively());
    EXPECT_NEAR(SavedVolume(file), 2000.0, 1e-6);
    QStandardPaths::setTestModeEnabled(false);
}

TEST_F(DesktopFileContentsTest, SavingTheAssemblySavesItsChangedParts) {
    MakePump();
    ASSERT_TRUE(workspace.OpenInTab(At("pump.SPARK/parts/shaft.SPARK")));
    auto box = session.ListFeatures().at(0);
    box.parameters["dx"] = 50.0;
    ASSERT_TRUE(session.UpdateFeature(box).ok);
    workspace.RefreshFromDocument();
    ASSERT_TRUE(workspace.OpenInTab(At("pump.SPARK")));
    Run("file.save");
    EXPECT_NEAR(SavedVolume(At("pump.SPARK")), 8000.0, 1e-6) << Error();
    EXPECT_FALSE(workspace.IsModified());
}

TEST_F(DesktopFileContentsTest, ReleasingStartsTheRevisions) {
    MakePump();
    const auto revisions = [](QDialog& window) {
        std::string all;
        for (int row = 0; row < Table(window).rowCount(); ++row) { // pump, cover, shaft
            all += Table(window).item(row, 2)->text().toStdString() + "|";
        }
        return all;
    };
    UseWindow([&](QDialog& window) {
        EXPECT_EQ(revisions(window), "|||");
        Choose(window, QStringLiteral("pump"));
        Answer(QMessageBox::Yes);
        window.findChild<QPushButton*>(QStringLiteral("releaseContained"))->click();
        EXPECT_EQ(revisions(window), "A|A|A|") << Note(window);
    });
    const auto shown = [this]() { return spark3d::document::ParseProjectProperties(session.Record(spark3d::document::kProjectRecord)).revision; };
    EXPECT_EQ(shown(), "A");
    EXPECT_FALSE(workspace.IsModified());

    ASSERT_TRUE(workspace.OpenInTab(At("pump.SPARK/parts/shaft.SPARK")));
    EXPECT_EQ(shown(), "A");
    auto box = session.ListFeatures().at(0);
    for (const double width : {50.0, 60.0}) {
        box.parameters["dx"] = width;
        ASSERT_TRUE(session.UpdateFeature(box).ok);
        Run("file.save");
        EXPECT_EQ(shown(), "B");
        EXPECT_FALSE(workspace.IsModified());
    }
    ASSERT_TRUE(workspace.OpenInTab(At("pump.SPARK")));
    EXPECT_EQ(shown(), "B") << "the assembly is another one too";
    Run("file.save");
    UseWindow([&](QDialog& window) { EXPECT_EQ(revisions(window), "B, in work|A|B, in work|"); });
}

TEST_F(DesktopFileContentsTest, ALinkedPartChangesOnlyWhenTheUserTakesItOver) {
    SavePart("bolt.SPARK", 20);
    PlaceParts(kAsk);
    Run("file.new");
    SaveAs(At("pump.SPARK"));
    Place(At("bolt.SPARK"), QStringLiteral("placeLink"));
    Run("file.save");
    Click(QStringLiteral("closeAction"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    ASSERT_TRUE(QFile::remove(At("bolt.SPARK")));

    ASSERT_TRUE(workspace.OpenInTab(At("pump.SPARK")));
    EXPECT_NE(Error().find("missing, so it shows the copies"), std::string::npos) << Error();
    ASSERT_EQ(session.ListBodies().size(), 1U);
    EXPECT_NEAR(session.ListBodies()[0].volume, 2000.0, 1e-6);
    Click(QStringLiteral("closeAction"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    SavePart("bolt.SPARK", 40);
    ASSERT_TRUE(workspace.OpenInTab(At("pump.SPARK")));
    EXPECT_NE(Error().find("have changed since it was saved: bolt"), std::string::npos) << Error();
    EXPECT_NEAR(session.ListBodies()[0].volume, 2000.0, 1e-6);
    EXPECT_FALSE(workspace.IsModified());
    Run("asm.update");
    EXPECT_NEAR(session.ListBodies()[0].volume, 4000.0, 1e-6) << Error();
}
