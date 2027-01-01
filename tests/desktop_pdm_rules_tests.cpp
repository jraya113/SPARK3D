// Folder Rights, Archive, Own State and the patterns of the Spark Vault tab.
#include "desktop_pdm_fixture.hpp"

#include <QComboBox>
#include <QCryptographicHash>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>

#include <map>
#include <string>

namespace {

class DesktopPdmRulesTest : public DesktopPdmTest {
protected:
    static void Shoot(QDialog& dialog, const char* name) {
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QLatin1Char('/') + QString::fromLatin1(name) + QStringLiteral(".png"));
        }
    }
    pdm::Id Store(const std::string& path) {
        const QByteArray text = QByteArray::fromStdString(path);
        const std::string hash = QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex().toStdString();
        const auto upload = vault->IncomingFolder() / "rules";
        QFile out(QString::fromStdU16String(upload.u16string()));
        EXPECT_TRUE(out.open(QIODevice::WriteOnly) && out.write(text) == text.size());
        out.close();
        vault->AcceptContent(upload, hash);
        pdm::CommitItem item;
        item.path = path;
        item.content = hash;
        return vault->CommitFiles(ada, {{item}, "Stored", false, "elsewhere"}).front();
    }
    QTreeWidgetItem* Line(const char* name) {
        const auto found = workspace.findChild<QTreeWidget*>(QStringLiteral("pdmFolders"))->findItems(QString::fromLatin1(name), Qt::MatchExactly | Qt::MatchRecursive);
        return found.isEmpty() ? nullptr : found.front();
    }
    void Go(const char* name) {
        auto* line = Line(name);
        ASSERT_TRUE(line) << name;
        line->treeWidget()->setCurrentItem(line);
        Settle();
    }
    template <typename Field>
    static Field* In(QDialog& dialog, const char* name) { return dialog.findChild<Field*>(QString::fromLatin1(name)); }

    const pdm::Vault::User ada{"ada", pdm::Role::Administrator};
};

TEST_F(DesktopPdmRulesTest, AFolderIsOnlyForSome) {
    const auto motors = vault->AddFolder(ada, 0, "Motors");
    Store("Motors/rotor.stl");
    Connect();
    EXPECT_FALSE(Page().Can(spark3d::ui::desktop::PdmCommand::FolderRights)) << "choose a folder first";
    Go("Motors");
    Next<QDialog>([&](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmFolderRightsDialog"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return In<QComboBox>(dialog, "right:ben") != nullptr; }, 20000));
        EXPECT_FALSE(In<QComboBox>(dialog, "right:ada")) << "an administrator";
        auto* right = In<QComboBox>(dialog, "right:ben");
        right->setCurrentIndex(right->findData(pdm::kNoAccess));
        emit right->activated(right->currentIndex());
        const auto* state = In<QLabel>(dialog, "pdmFolderRightsState");
        ASSERT_TRUE(QTest::qWaitFor([&]() { return state->text().startsWith(QStringLiteral("Changed")); }, 20000)) << state->text().toStdString();
        EXPECT_EQ(In<QComboBox>(dialog, "right:ben")->currentData().toInt(), pdm::kNoAccess);
        Shoot(dialog, "pdm-folder-rights");
        dialog.reject();
    });
    Click("pdmFolderRightsButton");
    Settle();
    EXPECT_EQ(vault->RightsOfFolder(ada, motors), (std::vector<pdm::FolderRight>{{"ben", pdm::kNoAccess}}));
}

TEST_F(DesktopPdmRulesTest, ButtonsFollowTheRightsOfTheFolder) {
    using C = spark3d::ui::desktop::PdmCommand;
    const auto motors = vault->AddFolder(ada, 0, "Motors");
    const auto pumps = vault->AddFolder(ada, 0, "Pumps");
    vault->AddFolder(ada, 0, "Secret");
    Store("Motors/rotor.stl");
    Store("Pumps/wheel.stl");
    vault->SetRightsOfFolder(ada, motors, {{"ben", 0}});
    vault->SetRightsOfFolder(ada, pumps, {{"ben", 2}});
    vault->SetRightsOfFolder(ada, vault->FolderAt("Secret/x"), {{"", pdm::kNoAccess}});
    Connect(QStringLiteral("ben"), QStringLiteral("battery staple"));
    EXPECT_FALSE(Line("Secret"));
    EXPECT_TRUE(Page().Can(C::NewFolder));
    Go("Motors");
    EXPECT_FALSE(Page().Can(C::NewFolder));
    SelectFile(QStringLiteral("rotor.stl"));
    EXPECT_FALSE(Page().Can(C::CheckOut));
    Go("Pumps");
    EXPECT_TRUE(Page().Can(C::Archive));
    SelectFile(QStringLiteral("wheel.stl"));
    EXPECT_TRUE(Page().Can(C::CheckOut));
    EXPECT_TRUE(Page().Can(C::Release));
}

TEST_F(DesktopPdmRulesTest, AFolderIsPutAwayAndComesBack) {
    using C = spark3d::ui::desktop::PdmCommand;
    vault->AddFolder(ada, vault->AddFolder(ada, 0, "Old"), "Inside");
    Store("Old/Inside/rotor.stl");
    Connect();
    EXPECT_FALSE(Line("Archive"));
    Go("Old");
    Next<QMessageBox>([](QMessageBox& box) { box.button(QMessageBox::Yes)->click(); });
    Click("pdmArchiveButton");
    Settle();
    ASSERT_TRUE(Line("Archive"));
    EXPECT_EQ(Line("Old")->parent(), Line("Archive"));
    Go("Inside");
    EXPECT_EQ(Table()->rowCount(), 1) << "its files can still be read";
    EXPECT_FALSE(Page().Can(C::NewFolder));
    EXPECT_FALSE(Page().Can(C::Delete));
    SelectFile(QStringLiteral("rotor.stl"));
    EXPECT_FALSE(Page().Can(C::CheckOut));
    EXPECT_TRUE(Page().Can(C::GetLatest));
    Next<QMessageBox>([](QMessageBox& box) {
        EXPECT_TRUE(box.text().contains(QStringLiteral("Old"))) << "the whole folder";
        box.button(QMessageBox::Yes)->click();
    });
    Click("pdmArchiveButton");
    Settle();
    EXPECT_FALSE(Line("Archive"));
    EXPECT_TRUE(vault->Archive().empty());
}

TEST_F(DesktopPdmRulesTest, TheVaultGetsPatternsAndStatesOfItsOwn) {
    const auto motors = vault->AddFolder(ada, 0, "Motors");
    const auto part = Store("rotor.stl");
    Connect();
    SelectFile(QStringLiteral("rotor.stl"));
    Click("pdmOwnStateButton");
    Settle();
    EXPECT_TRUE(vault->Settings().stages.empty()) << "it only says that there are none";
    Next<QDialog>([&](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmVaultSettingsDialog"));
        Next<QDialog>([&](QDialog& rules) {
            ASSERT_EQ(rules.objectName(), QStringLiteral("pdmVaultRulesDialog"));
            In<QPushButton>(rules, "pdmPatternsAdd")->click();
            rules.accept();
            EXPECT_TRUE(rules.isVisible()) << "without a pattern";
            Type(rules, "pattern:0", QStringLiteral("M-####"));
            Type(rules, "next:0", QStringLiteral("12"));
            In<QComboBox>(rules, "type:0")->setCurrentIndex(1);
            In<QComboBox>(rules, "folder:0")->setCurrentIndex(1);
            In<QPushButton>(rules, "pdmStagesAdd")->click();
            In<QPushButton>(rules, "pdmStagesAdd")->click();
            In<QPushButton>(rules, "pdmStagesRemove")->click();
            Type(rules, "stage:0", QStringLiteral("Waiting for a Quote"));
            In<QComboBox>(rules, "state:0")->setCurrentIndex(1);
            Shoot(rules, "pdm-vault-rules");
            rules.accept();
        });
        In<QPushButton>(dialog, "pdmMoreRules")->click();
        In<QCheckBox>(dialog, "pdmSecondPerson")->setChecked(true);
        In<QCheckBox>(dialog, "pdmBrowser")->setChecked(true);
        Shoot(dialog, "pdm-vault-settings-more");
        dialog.accept();
    });
    Click("pdmVaultSettingsButton");
    Settle();
    const auto settings = vault->Settings();
    EXPECT_EQ(settings.numberRules, (std::vector<pdm::NumberRule>{{{"M-####", 12}, pdm::kPartType, motors}}));
    EXPECT_EQ(settings.stages, (std::vector<pdm::Stage>{{"Waiting for a Quote", pdm::State::InReview, pdm::Role::Editor}}));
    EXPECT_TRUE(settings.reviews.secondPerson);
    EXPECT_TRUE(settings.browser);

    SelectFile(QStringLiteral("rotor.stl"));
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmStageDialog"));
        In<QPlainTextEdit>(dialog, "pdmStageComment")->setPlainText(QStringLiteral("Asked two shops"));
        Shoot(dialog, "pdm-own-state");
        dialog.accept();
    });
    Click("pdmOwnStateButton");
    Settle();
    EXPECT_EQ(vault->Files({part})[0].stage, "Waiting for a Quote");
    EXPECT_EQ(vault->Files({part})[0].state, pdm::State::InReview);
    EXPECT_FALSE(Table()->findItems(QStringLiteral("Waiting for a Quote"), Qt::MatchExactly).isEmpty());
}

} // namespace
