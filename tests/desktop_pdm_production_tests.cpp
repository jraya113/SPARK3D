// Part numbers, pictures in the list and files for production, as the user of the Spark Vault tab meets them.
#include "desktop_pdm_fixture.hpp"

#include "annotation_rule_store.hpp"
#include "company_rules.hpp"
#include "pdm_pictures.hpp"
#include "pdm_release_files.hpp"
#include "release_maker.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/package/file_links.hpp"
#include "spark3d/package/part_numbers.hpp"
#include "spark3d/services/pdm/vault_client.hpp"

#include <QComboBox>
#include <QCryptographicHash>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QSpinBox>

#include <filesystem>
#include <fstream>
#include <functional>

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

TEST_F(DesktopPdmProductionTest, NewNumbersInPartsAreNoChangeForTheAssembly) {
    Connect();
    Number(QStringLiteral("P-####"));
    for (const bool hasNumber : {false, true}) {
        const QString name = hasNumber ? QStringLiteral("second") : QStringLiteral("first");
        const auto bolt = std::filesystem::path(Copy("").toStdU16String()) / (name.toStdString() + " bolt.SPARK");
        spark3d::document::DocumentSession part;
        spark3d::document::FeatureNode box;
        box.type = spark3d::document::FeatureType::Box;
        box.parameters = {{"dx", 10}, {"dy", 10}, {"dz", 20}};
        ASSERT_TRUE(part.AddFeature(box).ok);
        std::filesystem::create_directories(bolt.parent_path());
        ASSERT_TRUE(spark3d::document::SaveDocument(part.ExportState(), bolt));

        Run("file.new");
        spark3d::document::ComponentLibrary library;
        spark3d::document::FeatureNode placed;
        placed.type = spark3d::document::FeatureType::Component;
        placed.name = "Bolt";
        placed.componentFile = spark3d::document::ComponentFileName(bolt);
        placed.component = library.Load(placed);
        ASSERT_TRUE(session.AddFeature(placed).ok);
        if (hasNumber) {
            ASSERT_TRUE(session.SetRecord("project", R"({"partNumber":"MY-1"})").ok);
        }
        NextNewFile(name, QStringLiteral("Assembly"), true);
        Click("pdmAddDocumentButton");
        SettleFiles();
        QCoreApplication::processEvents();
        EXPECT_EQ(FileAt((name.toStdString() + " bolt.SPARK").c_str()).properties.at("Part number").substr(0, 2), "P-");
        EXPECT_FALSE(QString::fromStdString(Error()).contains(QStringLiteral("hanged"))) << Error();
        // The check of the parts comes a moment after each change. On a busy computer one falls between the new number and its reading.
        QTest::qWait(300);
        const auto* update = workspace.findChild<QToolButton*>(QStringLiteral("localUpdateButton"));
        EXPECT_TRUE(QTest::qWaitFor([&]() { return !update->isEnabled(); }, 5000));
        const auto features = session.ListFeatures();
        ASSERT_EQ(features.size(), 1U);
        EXPECT_TRUE(features[0].component->copy.empty());
        EXPECT_NE(features[0].component->records.at("project").find("P-"), std::string::npos) << "the assembly knows the number";
        EXPECT_FALSE(title.ends_with("*")) << title;
    }
}

TEST_F(DesktopPdmProductionTest, EveryoneGetsTheAnnotationRulesOfTheCompany) {
    using namespace spark3d::ui::desktop;
    spark3d::mbd::RuleSet rules;
    rules.name = "Our parts";
    rules.rules = {{spark3d::mbd::RuleTarget::Holes, 0.0, 0.0, spark3d::mbd::RuleWrites::HoleCallout, "H13"}};
    EXPECT_FALSE(SharingWith(nullptr).isAllowed);
    Connect();
    const auto sharing = SharingWith(&Page());
    ASSERT_TRUE(sharing.isAllowed);
    const auto sent = sharing.send({}, {rules});
    ASSERT_TRUE(sent) << sent.error;
    EXPECT_EQ(vault->AnnotationRules(), sent.value);
    EXPECT_FALSE(sharing.send({}, {})) << "They are others than this window has seen";

    // The next one who connects has them, and may not change them.
    Next<QMessageBox>([](QMessageBox& box) { box.button(QMessageBox::Yes)->click(); });
    Next<QDialog>([this](QDialog& dialog) {
        Type(dialog, "pdmUser", QStringLiteral("ben"));
        Type(dialog, "pdmPassword", QStringLiteral("battery staple"));
        dialog.accept();
    });
    Click("pdmConnectButton");
    Settle();
    ASSERT_TRUE(Page().IsConnected()) << Error();
    EXPECT_EQ(CompanyRules(), std::vector{rules});
    EXPECT_EQ(CompanyVault(), QStringLiteral("Workshop"));
    EXPECT_FALSE(SharingWith(&Page()).isAllowed);
    KeepCompanyRules({}, {}); // For the tests that follow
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

    const auto made = MakeReleaseFiles(file, QStringLiteral("B"), {}, file.parent_path(), std::filesystem::path(all.toStdU16String()), []() { return false; });
    EXPECT_TRUE(made.problems.isEmpty()) << made.problems.join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(made.files.size(), 4U);
    EXPECT_EQ(NamesIn(all), (QStringList{QStringLiteral("arm Rev B.pdf"), QStringLiteral("arm Rev B.step"), QStringLiteral("arm Sheet 1 Rev B.dxf"),
                                         QStringLiteral("arm Sheet 2 Rev B.dxf")}));
    EXPECT_TRUE(ContentOf(all + QStringLiteral("/arm Rev B.pdf")).startsWith("%PDF"));
    EXPECT_TRUE(ContentOf(all + QStringLiteral("/arm Sheet 1 Rev B.dxf")).contains("\nB\n") ||
                ContentOf(all + QStringLiteral("/arm Sheet 1 Rev B.dxf")).contains("\nB\r\n"))
        << "the title block has the revision";

    const auto stopped = MakeReleaseFiles(file, QStringLiteral("B"), {}, file.parent_path(), std::filesystem::path(none.toStdU16String()), []() { return true; });
    EXPECT_TRUE(stopped.files.empty());
    const auto step = MakeReleaseFiles(file, {}, {false, false, true}, file.parent_path(), std::filesystem::path(none.toStdU16String()), []() { return false; });
    EXPECT_EQ(NamesIn(none), QStringList{QStringLiteral("arm.step")});
    EXPECT_TRUE(step.problems.isEmpty());

    std::ofstream(PathIn("broken.SPARK")) << "no model";
    const auto broken = MakeReleaseFiles(PathIn("broken.SPARK"), {}, {}, file.parent_path(), std::filesystem::path(none.toStdU16String()), []() { return false; });
    EXPECT_EQ(broken.problems.size(), 1);
    EXPECT_EQ(SmallPicture(PathIn("broken.SPARK")), "");
    EXPECT_NE(SmallPicture(file), "");
}

/// An assembly that kept a copy of its bolt before the bolt got longer, in a file with a drawing of it beside it
class ProductionOfAnAssemblyTest : public DesktopPdmProductionTest {
protected:
    void SetUp() override {
        DesktopPdmProductionTest::SetUp();
        ASSERT_TRUE(QDir().mkpath(folder.filePath(QStringLiteral("release"))));
        SaveBolt(5);
        SaveUser("group", "bolt");
        SaveUser("frame", "group");
        namespace drawing = spark3d::drawing;
        auto sheets = drawing::NewDrawing();
        drawing::View view;
        view.frame = drawing::FrameOf(drawing::StandardView::Front);
        view.at = {100.0, 150.0};
        static_cast<void>(drawing::AddView(sheets, sheets.sheets[0], view));
        spark3d::document::SheetFile file;
        file.models = {{0, spark3d::document::ComponentFileName(At("frame"))}};
        file.properties = {{"drawing", drawing::Serialize(sheets)}};
        ASSERT_TRUE(spark3d::document::SaveSheetFile(file, At("plan")));
        SaveBolt(8);
    }
    std::filesystem::path At(const std::string& name) const { return PathIn("release") / (name + ".SPARK"); }

    void SaveBolt(double height) const {
        spark3d::document::DocumentSession part;
        spark3d::document::FeatureNode box;
        box.type = spark3d::document::FeatureType::Box;
        box.parameters = {{"dx", 10}, {"dy", 10}, {"dz", height}};
        ASSERT_TRUE(part.AddFeature(box).ok);
        ASSERT_TRUE(spark3d::document::SaveDocument(part.ExportState(), At("bolt")));
    }
    void SaveUser(const std::string& name, const std::string& used) const {
        spark3d::document::DocumentSession assembly;
        spark3d::document::ComponentLibrary library;
        spark3d::document::FeatureNode f;
        f.type = spark3d::document::FeatureType::Component;
        f.componentFile = spark3d::document::ComponentFileName(At(used));
        f.component = library.Load(f);
        ASSERT_TRUE(assembly.AddFeature(f).ok);
        ASSERT_TRUE(spark3d::document::SaveDocument(assembly.ExportState(), At(name), spark3d::document::LinkedCopies::Keep));
    }
    spark3d::ui::desktop::MadeFiles Make(const std::string& name, const QString& target) const {
        EXPECT_TRUE(QDir().mkpath(target));
        return MakeReleaseFiles(At(name), QStringLiteral("A"), {}, PathIn("release"), std::filesystem::path(target.toStdU16String()), []() { return false; });
    }
    static double VolumeIn(const QString& step) {
        const auto model = spark3d::io::IoPipeline::ImportStep(std::filesystem::path(step.toStdU16String()));
        EXPECT_TRUE(model) << model.error;
        double volume = 0.0;
        const std::function<void(const spark3d::io::AssemblyNode&)> add = [&](const spark3d::io::AssemblyNode& node) {
            if (node.children.empty()) {
                volume += spark3d::kernel::KernelAdapter::ComputeVolume(node.shape).value;
            }
            for (const auto& child : node.children) {
                add(child);
            }
        };
        for (const auto& root : model.value.roots) {
            add(root);
        }
        return volume;
    }
    /// Without what differs each time: the time and the number of the file
    static QString PlainPdf(const QString& path) {
        QString text = QString::fromLatin1(ContentOf(path));
        static const QRegularExpression kTime(QStringLiteral("D:\\d{14}[^)]*|\\d{4}-\\d\\d-\\d\\dT[^<]*|uuid:[0-9a-f-]+|/ID \\[[^\\]]*\\]"));
        return text.remove(kTime);
    }
    pdm::Id Store(const std::string& name, const std::vector<std::string>& uses) {
        const auto hash = QCryptographicHash::hash(ContentOf(QString::fromStdU16String(At(name).u16string())), QCryptographicHash::Sha256).toHex().toStdString();
        const auto upload = vault->IncomingFolder() / name;
        std::filesystem::copy_file(At(name), upload);
        vault->AcceptContent(upload, hash);
        pdm::CommitItem item;
        item.path = name + ".SPARK";
        item.content = hash;
        item.uses = uses;
        return vault->CommitFiles({"ada", pdm::Role::Administrator}, {{item}, "First", false, "elsewhere"}).front();
    }
};

TEST_F(ProductionOfAnAssemblyTest, ShowsTheReleasedPartsAndNotTheCopies) {
    const pdm::Id bolt = Store("bolt", {});
    const pdm::Id group = Store("group", {"bolt.SPARK"});
    const pdm::Id frame = Store("frame", {"group.SPARK"});
    const pdm::Id plan = Store("plan", {"frame.SPARK"});
    vault->SetState({"ada", pdm::Role::Administrator}, {bolt, group, frame, plan}, pdm::State::Released, {});
    Connect();
    SettleFiles();
    const auto fetch = [&](pdm::Id file) {
        const auto releases = vault->Details(file).releases;
        ASSERT_EQ(releases.size(), 1U);
        EXPECT_EQ(releases[0].problem, "");
        for (const auto& made : releases[0].files) {
            std::filesystem::copy_file(vault->ContentPath(made.content), PathIn("") / made.name);
        }
    };
    fetch(frame);
    fetch(plan);
    EXPECT_NEAR(VolumeIn(folder.filePath(QStringLiteral("frame Rev A.step"))), 800.0, 1e-3);

    // The same drawing of an assembly that was saved with the long bolt, and with the short one
    const QString now = folder.filePath(QStringLiteral("now"));
    const QString before = folder.filePath(QStringLiteral("before"));
    SaveUser("group", "bolt");
    SaveUser("frame", "group");
    EXPECT_EQ(Make("plan", now).problems, QStringList());
    SaveBolt(5);
    EXPECT_EQ(Make("plan", before).problems, QStringList());
    const QString dxf = QStringLiteral("/plan Rev A.dxf");
    const QString pdf = QStringLiteral("/plan Rev A.pdf");
    ASSERT_FALSE(ContentOf(folder.path() + dxf).isEmpty());
    EXPECT_EQ(ContentOf(folder.path() + dxf), ContentOf(now + dxf));
    EXPECT_NE(ContentOf(folder.path() + dxf), ContentOf(before + dxf));
    ASSERT_FALSE(ContentOf(folder.path() + pdf).isEmpty());
    EXPECT_EQ(PlainPdf(folder.path() + pdf), PlainPdf(now + pdf));
    EXPECT_NE(PlainPdf(folder.path() + pdf), PlainPdf(before + pdf));
}

TEST_F(ProductionOfAnAssemblyTest, MakesNothingWhenAPartCannotBeUsed) {
    const QString target = folder.filePath(QStringLiteral("none"));
    std::filesystem::remove(At("bolt")); // Deep inside, and both assemblies still have copies.
    for (const char* name : {"frame", "plan"}) {
        const auto made = Make(name, target);
        EXPECT_TRUE(made.files.empty()) << name;
        ASSERT_EQ(made.problems.size(), 1) << name;
        EXPECT_TRUE(made.problems.front().contains(QStringLiteral("bolt.SPARK was not found"))) << made.problems.front().toStdString();
    }
    EXPECT_EQ(NamesIn(target), QStringList());

    // A file elsewhere on this computer is none of the release.
    SaveBolt(8);
    std::filesystem::rename(At("bolt"), PathIn("bolt.SPARK"));
    ASSERT_EQ(spark3d::package::ChangeFileLinks(At("group"), [](const std::string&) { return std::string("../bolt.SPARK"); }), "");
    const auto made = Make("frame", target);
    EXPECT_TRUE(made.files.empty());
    EXPECT_TRUE(made.problems.join(QLatin1Char(' ')).contains(QStringLiteral("bolt.SPARK does not belong to these files")))
        << made.problems.join(QLatin1Char(' ')).toStdString();
}

} // namespace
