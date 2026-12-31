// Part numbers, pictures in the list and files for production, as the user of the Spark Vault tab meets them.
#include "desktop_pdm_fixture.hpp"

#include "pdm_pictures.hpp"
#include "pdm_release_files.hpp"
#include "release_maker.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/package/part_numbers.hpp"
#include "spark3d/services/pdm/vault_client.hpp"

#include <QComboBox>
#include <QCryptographicHash>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>

#include <filesystem>
#include <fstream>

namespace {

using spark3d::ui::desktop::MakeReleaseFiles;
using spark3d::ui::desktop::SmallPicture;

constexpr int kNumberColumn = 11;

QStringList NamesIn(const QString& folder) { return QDir(folder).entryList(QDir::Files, QDir::Name); }

QByteArray ContentOf(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

class DesktopPdmProductionTest : public DesktopPdmTest {
protected:
    void Number(const QString& pattern) {
        Next<QDialog>([pattern](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmVaultSettingsDialog"));
            dialog.findChild<QCheckBox*>(QStringLiteral("pdmGivesNumbers"))->setChecked(true);
            Type(dialog, "pdmNumberPattern", QStringLiteral("P-"));
            dialog.accept();
            ASSERT_TRUE(dialog.isVisible()) << "a pattern needs a place for the digits";
            Type(dialog, "pdmNumberPattern", pattern);
            dialog.findChild<QSpinBox*>(QStringLiteral("pdmNextNumber"))->setValue(7);
            if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
                dialog.grab().save(pictures + QStringLiteral("/pdm-vault-settings.png"));
            }
            dialog.accept();
        });
        Click("pdmVaultSettingsButton");
        Settle();
    }
    void ReleaseFile(const QString& name) {
        SelectFile(name);
        NextText(QStringLiteral("Checked"));
        Click("pdmReleaseButton");
        SettleFiles();
    }
    void SettleFiles() {
        ASSERT_TRUE(QTest::qWaitFor([this]() { return Page().IsIdle() && Page().ReleaseFiles().IsIdle(); }, 60000)) << Error();
    }
    pdm::FileInfo FileAt(const char* path) const { return vault->FilesAt({path}).front(); }
    bool HasPicture(int row) {
        const QImage icon = Table()->item(row, 0)->icon().pixmap(40, 40).toImage();
        for (int y = 0; y < icon.height(); ++y) {
            for (int x = 0; x < icon.width(); ++x) {
                if (qAlpha(icon.pixel(x, y)) != 0) {
                    return true;
                }
            }
        }
        return false;
    }
};

TEST_F(DesktopPdmProductionTest, GivesNumbersThatTheOpenDocumentKnows) {
    Connect();
    EXPECT_TRUE(Table()->isColumnHidden(kNumberColumn));
    Number(QStringLiteral("P-####"));
    AddPart(QStringLiteral("bracket"), true);
    EXPECT_FALSE(Table()->isColumnHidden(kNumberColumn));
    EXPECT_EQ(Text("pdmTable", 0, kNumberColumn), "P-0007");
    const auto inside = spark3d::package::PartNumbersIn(std::filesystem::path(Copy("bracket.SPARK").toStdU16String()));
    ASSERT_EQ(inside.size(), 1U);
    EXPECT_EQ(inside.begin()->second, "P-0007");

    // The open document has the number too, so that saving it does not take it away again.
    Edit();
    Run("file.save");
    EXPECT_FALSE(title.ends_with("*")) << title << Error();
    SelectFile(QStringLiteral("bracket.SPARK"));
    NextCheckIn(QStringLiteral("Longer"), false);
    Click("pdmCheckInButton");
    Settle();
    EXPECT_EQ(Text("pdmTable", 0, 3), "2") << Error();
    EXPECT_EQ(Text("pdmTable", 0, kNumberColumn), "P-0007");
    EXPECT_EQ(vault->Settings().numbers.next, 8);
}

TEST_F(DesktopPdmProductionTest, TheListHasPictures) {
    Connect();
    AddPart(QStringLiteral("bracket"), false);
    const auto id = FileAt("bracket.SPARK").id;
    EXPECT_EQ(vault->Pictures({id}).size(), 1U) << "it came with the file";
    ASSERT_TRUE(QTest::qWaitFor([this]() { return HasPicture(0); }, 20000));
    EXPECT_GE(Table()->rowHeight(0), 44);

    // A file that came without a picture gets one, and the vault keeps it.
    AddBox(3, 3, 3);
    const auto place = PathIn("other.SPARK");
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), place));
    const auto bytes = ContentOf(QString::fromStdU16String(place.u16string()));
    const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
    pdm::VaultClient ben({QStringLiteral("127.0.0.1"), server->Port(), pdm::FingerprintOf(PathIn("server vault"))});
    static_cast<void>(ben.Connect());
    ben.SignIn("ben", "battery staple");
    ben.Upload(place, hash);
    pdm::Commit commit;
    commit.computer = "PC";
    pdm::CommitItem item;
    item.path = "other.SPARK";
    item.content = hash;
    commit.items.push_back(item);
    static_cast<void>(ben.CommitFiles(commit));
    Click("pdmRefreshButton");
    const auto other = FileAt("other.SPARK").id;
    EXPECT_TRUE(QTest::qWaitFor([&]() { return Table()->rowCount() == 2 && HasPicture(1) && vault->Pictures({other}).size() == 1; }, 30000)) << Error();
    Settle();

    auto* toggle = Button("pdmShowsPictures");
    if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
        workspace.grab().save(pictures + QStringLiteral("/pdm-pictures.png"));
    }
    toggle->click();
    EXPECT_FALSE(HasPicture(0));
    EXPECT_LT(Table()->rowHeight(0), 44);
    toggle->click();
    EXPECT_TRUE(HasPicture(0));
}

TEST_F(DesktopPdmProductionTest, AReleaseMakesFiles) {
    Connect();
    AddPart(QStringLiteral("bracket"), false);
    ReleaseFile(QStringLiteral("bracket.SPARK"));
    const auto releases = vault->Details(FileAt("bracket.SPARK").id).releases;
    ASSERT_EQ(releases.size(), 1U) << Error();
    EXPECT_EQ(releases[0].problem, "");
    ASSERT_EQ(releases[0].files.size(), 1U);
    EXPECT_EQ(releases[0].files[0].name, "bracket Rev A.step");
    SelectFile(QStringLiteral("bracket.SPARK"));
    EXPECT_EQ(Property(QStringLiteral("Files for production")), QStringLiteral("bracket Rev A.step"));

    const QString target = folder.filePath(QStringLiteral("workshop"));
    ASSERT_TRUE(QDir().mkpath(target));
    Next<QDialog>([&](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmProductionDialog"));
        auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("pdmProductionFiles"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return table->rowCount() == 1 && table->isEnabled(); }, 10000));
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QStringLiteral("/pdm-production.png"));
        }
        Next<QFileDialog>([&](QFileDialog& chooser) {
            chooser.setDirectory(target);
            chooser.findChild<QLineEdit*>(QStringLiteral("fileNameEdit"))->setText(target); // The list of folders may still be loading.
            static_cast<QDialog&>(chooser).accept();
        });
        dialog.findChild<QPushButton*>(QStringLiteral("pdmProductionSaveAll"))->click();
        auto* state = dialog.findChild<QLabel*>(QStringLiteral("pdmProductionState"));
        EXPECT_TRUE(QTest::qWaitFor([&]() { return state->text().startsWith(QStringLiteral("Saved")); }, 10000)) << state->text().toStdString();

        // They can be made once more.
        dialog.findChild<QPushButton*>(QStringLiteral("pdmProductionMake"))->click();
        EXPECT_TRUE(QTest::qWaitFor([&]() { return state->text().startsWith(QStringLiteral("Made 1")); }, 30000)) << state->text().toStdString();
        EXPECT_EQ(table->rowCount(), 1);
        dialog.reject();
    });
    Click("pdmProductionButton");
    SettleFiles();
    EXPECT_EQ(NamesIn(target), QStringList{QStringLiteral("bracket Rev A.step")});
    EXPECT_TRUE(ContentOf(target + QStringLiteral("/bracket Rev A.step")).startsWith("ISO-10303-21"));
}

TEST_F(DesktopPdmProductionTest, FilesThatAreMissingAreMadeAfterConnecting) {
    Connect();
    AddPart(QStringLiteral("bracket"), false);
    const auto id = FileAt("bracket.SPARK").id;
    vault->SetState({"ada", pdm::Role::Administrator}, {id}, pdm::State::Released, {}); // By a program that ended right after
    ASSERT_EQ(vault->DueReleases("ada").size(), 1U);
    Click("pdmRefreshButton");
    SettleFiles();
    EXPECT_TRUE(vault->DueReleases("ada").empty()) << Error();
    EXPECT_EQ(vault->Details(id).releases.size(), 1U);
}

TEST_F(DesktopPdmProductionTest, OneComputerMakesTheFilesOfAll) {
    vault->AddUser({"ada", pdm::Role::Administrator}, {"cleo", pdm::Role::Approver}, "battery staple");
    Connect();
    AddPart(QStringLiteral("bracket"), false);
    Next<QDialog>([](QDialog& dialog) {
        auto* maker = dialog.findChild<QComboBox*>(QStringLiteral("pdmMaker"));
        ASSERT_NE(maker, nullptr);
        EXPECT_EQ(maker->count(), 3) << "nobody, ada and cleo, but not ben";
        maker->setCurrentText(QStringLiteral("ada"));
        dialog.accept();
    });
    Click("pdmVaultSettingsButton");
    Settle();
    EXPECT_EQ(vault->Settings().maker, "ada") << Error();
    const auto id = FileAt("bracket.SPARK").id;
    vault->SetState({"cleo", pdm::Role::Approver}, {id}, pdm::State::Released, {}); // On another computer
    ASSERT_TRUE(QTest::qWaitFor([&]() { return !vault->Details(id).releases.empty(); }, 60000)) << "without a click here";
    EXPECT_EQ(vault->Details(id).releases[0].author, "ada");
    SettleFiles();
}

TEST_F(DesktopPdmProductionTest, ADrawingGivesAPdfFileAndADxfFileForEachSheet) {
    AddBox(60, 40, 20);
    namespace drawing = spark3d::drawing;
    auto sheets = drawing::NewDrawing();
    static_cast<void>(drawing::AddSheet(sheets));
    static_cast<void>(drawing::AddSheet(sheets)); // Stays empty
    for (std::size_t i = 0; i < 2; ++i) {
        drawing::View view;
        view.frame = drawing::FrameOf(drawing::StandardView::Front);
        view.at = {100.0, 150.0};
        static_cast<void>(drawing::AddView(sheets, sheets.sheets[i], view));
    }
    auto state = session.ExportState();
    state.properties["drawing"] = drawing::Serialize(sheets);
    const auto file = PathIn("arm.SPARK");
    ASSERT_TRUE(spark3d::document::SaveDocument(state, file));
    const QString all = folder.filePath(QStringLiteral("all"));
    const QString none = folder.filePath(QStringLiteral("none"));
    ASSERT_TRUE(QDir().mkpath(all) && QDir().mkpath(none));

    const auto made = MakeReleaseFiles(file, QStringLiteral("B"), {}, std::filesystem::path(all.toStdU16String()), []() { return false; });
    EXPECT_TRUE(made.problems.isEmpty()) << made.problems.join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(made.files.size(), 4U);
    EXPECT_EQ(NamesIn(all), (QStringList{QStringLiteral("arm Rev B.pdf"), QStringLiteral("arm Rev B.step"), QStringLiteral("arm Sheet 1 Rev B.dxf"),
                                         QStringLiteral("arm Sheet 2 Rev B.dxf")}));
    EXPECT_TRUE(ContentOf(all + QStringLiteral("/arm Rev B.pdf")).startsWith("%PDF"));
    EXPECT_TRUE(ContentOf(all + QStringLiteral("/arm Sheet 1 Rev B.dxf")).contains("\nB\n") ||
                ContentOf(all + QStringLiteral("/arm Sheet 1 Rev B.dxf")).contains("\nB\r\n"))
        << "the title block has the revision";

    const auto stopped = MakeReleaseFiles(file, QStringLiteral("B"), {}, std::filesystem::path(none.toStdU16String()), []() { return true; });
    EXPECT_TRUE(stopped.files.empty());
    const auto step = MakeReleaseFiles(file, {}, {false, false, true}, std::filesystem::path(none.toStdU16String()), []() { return false; });
    EXPECT_EQ(NamesIn(none), QStringList{QStringLiteral("arm.step")});
    EXPECT_TRUE(step.problems.isEmpty());

    std::ofstream(PathIn("broken.SPARK")) << "no model";
    const auto broken = MakeReleaseFiles(PathIn("broken.SPARK"), {}, {}, std::filesystem::path(none.toStdU16String()), []() { return false; });
    EXPECT_EQ(broken.problems.size(), 1);
    EXPECT_EQ(SmallPicture(PathIn("broken.SPARK")), "");
    EXPECT_NE(SmallPicture(file), "");
}

} // namespace
