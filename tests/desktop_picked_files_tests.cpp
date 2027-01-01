// Documents inside a file that only Qt can open, as every file that is picked on a tablet
#include "desktop_test_fixture.hpp"
#include "picked_file.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/file_contents.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/package/manifest.hpp"

#include <QDirIterator>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStandardPaths>

namespace {

using spark3d::ui::desktop::CorePath;
using spark3d::ui::desktop::FileToLink;
using spark3d::ui::desktop::LastingPlaceOf;
using spark3d::ui::desktop::PickedFile;
using spark3d::ui::desktop::PickedOf;
using spark3d::ui::desktop::WritePickedFile;

class DesktopPickedFilesTest : public DesktopWorkspaceTest {
protected:
    /// table.SPARK is an assembly with a plate and the part "leg".
    DesktopPickedFilesTest() {
        QStandardPaths::setTestModeEnabled(true);
        workspace.SetRecoveryFolder(folder.filePath(QStringLiteral("recovery")));
        AddBox(100, 100, 10);
        PickFile(file);
        Run("file.save_as");
        Create("leg");
        AddBox(10, 10, 50);
        Run("asm.return");
        Run("file.save");
        spark3d::ui::desktop::HandleFilesAsOnATablet(true);
        Reopen();
    }
    ~DesktopPickedFilesTest() override {
        spark3d::ui::desktop::HandleFilesAsOnATablet(false);
        QStandardPaths::setTestModeEnabled(false);
    }

    void Reopen() {
        Click(QStringLiteral("closeAction"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        EXPECT_TRUE(workspace.OpenInTab(file)) << Error();
    }

    void Create(const char* name) {
        Select(Face("body_1", up));
        ClickAndUse(QStringLiteral("createPartButton"), [&](QDialog& panel) {
            panel.findChild<QLineEdit*>(QStringLiteral("partName"))->setText(QString::fromLatin1(name));
            Accept(panel);
        });
    }

    /// The address of the placed part, as the open assembly names it.
    QString Leg() {
        for (const auto& f : session.ListFeatures()) {
            if (f.component) {
                return QString::fromStdString(f.componentFile);
            }
        }
        return {};
    }

    void ChangeBox(double height) {
        auto box = session.ListFeatures().at(0);
        box.parameters["dz"] = height;
        ASSERT_TRUE(session.UpdateFeature(box).ok);
        workspace.RefreshFromDocument();
    }

    /// The names of the documents that the picked file itself holds, and not only the copy.
    std::string Names(const QString& picked) {
        std::string all;
        for (const auto& each : spark3d::document::ListContents(picked.toStdString()).value) {
            all += each.name + "|";
        }
        return all;
    }

    double SavedVolume(const QString& document) {
        const auto state = spark3d::document::LoadDocument(document.toStdString());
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

    void UseContents(const std::function<void(QDialog&, QTableWidget&)>& use) {
        bool wasThere = false;
        QTimer::singleShot(0, [&]() {
            auto* window = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(window, nullptr) << status;
            wasThere = true;
            use(*window, *window->findChild<QTableWidget*>(QStringLiteral("fileContentsTable")));
            window->reject();
        });
        Click(QStringLiteral("fileContentsAction"));
        EXPECT_TRUE(wasThere) << Error();
    }

    const QString file = folder.filePath(QStringLiteral("table.SPARK"));
    static constexpr double kPlate = 100'000.0;
};

} // namespace

TEST_F(DesktopPickedFilesTest, APartIsOpenedAndSavedIntoThePickedFile) {
    const QString leg = Leg();
    ASSERT_FALSE(leg.startsWith(file)) << "the core works on a copy";
    EXPECT_EQ(PickedOf(leg), file);
    ASSERT_TRUE(workspace.OpenInTab(leg)) << Error();
    EXPECT_EQ(title, "leg (in table)");
    ChangeBox(80);
    Run("file.save");
    EXPECT_FALSE(workspace.IsModified()) << Error();
    EXPECT_EQ(status.find(QDir::tempPath().toStdString()), std::string::npos) << status;
    EXPECT_EQ(Names(file), "table|leg|");
    EXPECT_NEAR(SavedVolume(file), kPlate + 8000.0, 1e-6);

    ASSERT_TRUE(workspace.OpenInTab(file));
    EXPECT_NEAR(Volume(LastBody()), 8000.0, 1e-6) << "the open assembly takes the change over";
}

TEST_F(DesktopPickedFilesTest, SavingKeepsWhatIsNewInThePickedFile) {
    ASSERT_TRUE(workspace.OpenInTab(Leg()));
    // Another program saved meanwhile.
    ASSERT_TRUE(spark3d::document::SaveDocument({}, (file + QStringLiteral("/parts/new.SPARK")).toStdString()));
    ChangeBox(80);
    Run("file.save");
    EXPECT_EQ(Names(file), "table|leg|new|") << Error();
    EXPECT_NEAR(SavedVolume(file), kPlate + 8000.0, 1e-6);
}

TEST_F(DesktopPickedFilesTest, AFileThatCannotBeReadIsNotChanged) {
    const QString leg = Leg();
    const QString away = folder.filePath(QStringLiteral("away.SPARK"));
    ASSERT_TRUE(QFile::rename(file, away));
    ASSERT_TRUE(QDir().mkdir(file)); // It is there, but cannot be read.
    bool isCalled = false;
    const auto written = WritePickedFile(leg, [&](const std::filesystem::path&) {
        isCalled = true;
        return spark3d::kernel::Result<bool>::Success(true);
    });
    EXPECT_FALSE(written);
    EXPECT_FALSE(isCalled);
    ASSERT_TRUE(QDir().rmdir(file));
    ASSERT_TRUE(QFile::rename(away, file));
    EXPECT_TRUE(PickedFile(leg).Error().isEmpty()) << "the copy is still whole";
}

#ifdef Q_OS_LINUX
TEST_F(DesktopPickedFilesTest, ASaveThatStoppedHalfwayIsFinishedByTheNext) {
    const QString leg = Leg();
    ASSERT_TRUE(workspace.OpenInTab(leg));
    const auto save = [&](bool isFull) {
        return WritePickedFile(leg, [&](const std::filesystem::path& path) {
            if (isFull) {
                EXPECT_TRUE(QFile::remove(file));
                EXPECT_TRUE(QFile::link(QStringLiteral("/dev/full"), file));
            }
            return spark3d::document::SaveDocument(session.ExportState(), path);
        });
    };
    EXPECT_FALSE(save(true));
    ASSERT_TRUE(QFile::remove(file));
    QFile half(file);
    ASSERT_TRUE(half.open(QIODevice::WriteOnly));
    half.write("PK");
    half.close();
    const auto saved = save(false);
    EXPECT_TRUE(saved) << saved.error;
    EXPECT_EQ(Names(file), "table|leg|");
}
#endif

TEST_F(DesktopPickedFilesTest, NewPartsGoIntoThePickedFile) {
    Create("foot 2");
    EXPECT_EQ(title, "foot 2 (in table)") << Error();
    EXPECT_EQ(Names(file), "table|foot 2|leg|");
    AddBox(5, 5, 5);
    Run("asm.return");
    Run("file.save");
    EXPECT_EQ(title, "table") << Error();
    EXPECT_NEAR(SavedVolume(file), kPlate + 5000.0 + 125.0, 1e-6);

    const auto cube = AddBox(20, 20, 20, {200, 0, 0});
    Select(cube);
    ClickAndUse(QStringLiteral("makePartButton"), [&](QDialog& panel) {
        panel.findChild<QLineEdit*>(QStringLiteral("partName"))->setText(QStringLiteral("cube"));
        Accept(panel);
    });
    Run("file.save");
    EXPECT_EQ(Names(file), "table|cube|foot 2|leg|") << Error();
    EXPECT_NEAR(SavedVolume(file), kPlate + 5000.0 + 125.0 + 8000.0, 1e-6);
}

TEST_F(DesktopPickedFilesTest, ADrawingGoesBesideItsModel) {
    QTimer::singleShot(50, &workspace, [&]() {
        auto* ask = workspace.findChild<QDialog*>(QStringLiteral("newDocumentDialog"));
        ASSERT_NE(ask, nullptr);
        ask->accept();
    });
    Click(QStringLiteral("newDrawingAction"));
    QApplication::processEvents();
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) { Accept(panel); });
    Run("file.save");
    EXPECT_FALSE(workspace.IsModified()) << Error();
    const auto contents = spark3d::document::ListContents(file.toStdString());
    ASSERT_EQ(contents.value.size(), 3U) << contents.error;
    const auto drawing = std::find_if(contents.value.begin(), contents.value.end(), [](const auto& each) { return each.kind == spark3d::package::Kind::Drawing; });
    ASSERT_NE(drawing, contents.value.end());
    EXPECT_TRUE(drawing->links.empty()) << "it shows the model in its own file";
}

TEST_F(DesktopPickedFilesTest, FileContentsChangesThePickedFile) {
    UseContents([&](QDialog& window, QTableWidget& table) {
        const auto click = [&](const char* button) { window.findChild<QPushButton*>(QLatin1String(button))->click(); };
        const auto note = [&]() { return window.findChild<QLabel*>(QStringLiteral("fileContentsNote"))->text().toStdString(); };
        ASSERT_EQ(table.rowCount(), 2);
        table.selectRow(1);
        QTimer::singleShot(0, []() {
            auto* ask = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(ask, nullptr);
            ask->setTextValue(QStringLiteral("foot"));
            ask->accept();
        });
        click("renameContained");
        EXPECT_EQ(Names(file), "table|foot|") << note();

        table.selectRow(0);
        Answer(QMessageBox::Yes);
        click("releaseContained");
        EXPECT_EQ(table.item(1, 2)->text(), QStringLiteral("A")) << note();

        table.selectRow(1);
        QTimer::singleShot(0, [this]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            NameFile(*dialog, folder.filePath(QStringLiteral("alone.SPARK")));
            static_cast<QDialog*>(dialog)->accept();
        });
        click("exportContained");
        EXPECT_EQ(note(), "Saved alone.SPARK.");
    });
    EXPECT_NEAR(SavedVolume(folder.filePath(QStringLiteral("alone.SPARK"))), 5000.0, 1e-6);
    EXPECT_TRUE(Leg().endsWith(QStringLiteral("/parts/foot.SPARK"))) << "the open assembly follows";
    EXPECT_EQ(spark3d::document::ParseProjectProperties(session.Record(spark3d::document::kProjectRecord)).revision, "A");
    Reopen();
    EXPECT_EQ(session.ListBodies().size(), 2U) << Error();
}

TEST_F(DesktopPickedFilesTest, SaveAsTakesThePartsAlong) {
    const QString copy = folder.filePath(QStringLiteral("copy.SPARK"));
    PickFile(copy);
    Run("file.save_as");
    EXPECT_EQ(title, "copy") << Error();
    EXPECT_EQ(PickedOf(Leg()), copy);
    ASSERT_TRUE(QFile::remove(file));
    EXPECT_EQ(Names(copy), "copy|leg|");
    EXPECT_NEAR(SavedVolume(copy), kPlate + 5000.0, 1e-6);
}

TEST_F(DesktopPickedFilesTest, RecentFilesNameThePickedFile) {
    ASSERT_TRUE(workspace.OpenInTab(Leg()));
    ChangeBox(80);
    Run("file.save");
    Click(QStringLiteral("homeTab"));
    auto* recent = workspace.findChild<QListWidget*>(QStringLiteral("recentFiles"));
    ASSERT_GT(recent->count(), 0);
    EXPECT_EQ(recent->item(0)->data(Qt::UserRole).toString(), file);
    for (int i = 0; i < recent->count(); ++i) {
        EXPECT_FALSE(recent->item(i)->data(Qt::UserRole).toString().contains(QStringLiteral("spark3d-open")));
    }
}

TEST_F(DesktopPickedFilesTest, ARecoveredPartGoesBackIntoThePickedFile) {
    ASSERT_TRUE(workspace.OpenInTab(Leg()));
    ChangeBox(80);
    workspace.SaveForRecovery();
    const QString copies = folder.filePath(QStringLiteral("recovery"));
    const auto notes = [&](const QString& pattern) {
        QStringList found;
        for (QDirIterator it(copies, {pattern}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            found << it.next();
        }
        return found;
    };
    ASSERT_TRUE(QTest::qWaitFor([&]() { return notes(QStringLiteral("*.json")).size() == 1; }, 5000));
    const QString left = copies + QStringLiteral("/crashed");
    ASSERT_TRUE(QDir().mkpath(left));
    for (const QString& each : notes(QStringLiteral("*.json")) + notes(QStringLiteral("*.spark3d"))) {
        ASSERT_TRUE(QFile::copy(each, left + QLatin1Char('/') + QFileInfo(each).fileName()));
    }
    workspace.SetRecoveryFolder(folder.filePath(QStringLiteral("other")));
    workspace.SetRecoveryFolder(copies);
    Answer(QMessageBox::Discard);
    Run("file.close");
    // The tablet cleared the copy away.
    ASSERT_TRUE(QDir(QFileInfo(CorePath(file)).path()).removeRecursively());

    QTimer::singleShot(0, [&]() { QApplication::activeModalWidget()->findChild<QPushButton*>(QStringLiteral("recoveryRestore"))->click(); });
    workspace.OfferRecovery();
    EXPECT_EQ(title, "leg (in table) *") << Error();
    Run("file.save");
    EXPECT_EQ(Names(file), "table|leg|") << Error();
    EXPECT_NEAR(SavedVolume(file), kPlate + 8000.0, 1e-6);
}

TEST_F(DesktopPickedFilesTest, ADocumentOfTheSameFileNeedsNoCopy) {
    const auto linked = FileToLink(Leg());
    ASSERT_TRUE(linked) << linked.error;
    EXPECT_EQ(linked.value, Leg());
    const auto place = LastingPlaceOf(Leg());
    EXPECT_EQ(place.file, file);
    EXPECT_EQ(spark3d::ui::desktop::PlaceNow(place), Leg());
}
