// The PDM tab together with a real server on this computer.
#include "database.hpp"
#include "desktop_pdm_fixture.hpp"
#include "file_preview.hpp"
#include "google_stand_in.hpp"
#include "pdm_page.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/services/pdm/vault.hpp"
#include "spark3d/services/pdm/vault_server.hpp"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMenu>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QSettings>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTcpServer>
#include <QtEndian>

#include <cmath>
#include <deque>
#include <limits>
#include <utility>
#include <vector>

namespace {

using spark3d::ui::desktop::HasPreview;
using spark3d::ui::desktop::PdmPreview;
using spark3d::ui::desktop::PreviewOf;

/// The web browser of the user, who allows everything. QTextBrowser has the slot that Qt needs for this.
class Browser final : public QTextBrowser {
public:
    Browser() { QDesktopServices::setUrlHandler(QStringLiteral("http"), this, "setSource"); }
    ~Browser() override { QDesktopServices::unsetUrlHandler(QStringLiteral("http")); }
    int visits = 0;

protected:
    void doSetSource(const QUrl& page, QTextDocument::ResourceType) override {
        ++visits;
        network.get(QNetworkRequest(spark3d::test::GoogleStandIn::Allow(page)));
    }

private:
    QNetworkAccessManager network;
};

TEST_F(DesktopPdmTest, AVaultInGoogleDriveNeedsNoServer) {
    spark3d::test::GoogleStandIn google;
    qputenv("SPARK3D_GOOGLE_STAND_IN", google.Address().toLatin1());
    Browser browser;
    const QString client = folder.filePath(QStringLiteral("client.json"));
    {
        QFile file(client);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(R"({"installed": {"client_id": "an id", "client_secret": "not a secret"}})");
    }
    const auto connect = [&](bool first, bool other) {
        Next<QDialog>([this, client, first, other](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmConnectDialog"));
            auto* place = dialog.findChild<QComboBox*>(QStringLiteral("pdmPlace"));
            EXPECT_EQ(place->currentIndex(), first ? 0 : 1); // The last choice is offered again.
            place->setCurrentIndex(1);
            EXPECT_FALSE(dialog.findChild<QLineEdit*>(QStringLiteral("pdmServer"))->isVisible());
            EXPECT_FALSE(dialog.findChild<QLineEdit*>(QStringLiteral("pdmPassword"))->isVisible());
            Type(dialog, "pdmUser", QStringLiteral("ada"));
            Type(dialog, "pdmFolder", folder.filePath(QStringLiteral("copies")));
            if (first) {
                Type(dialog, "pdmFolder", folder.filePath(QStringLiteral("copies G:\\Vault")));
                Type(dialog, "pdmGoogleClient", client);
                dialog.accept();
                EXPECT_TRUE(dialog.isVisible()) << "two paths in one field";
                Type(dialog, "pdmFolder", folder.filePath(QStringLiteral("copies")));
                Type(dialog, "pdmGoogleClient", QString());
                dialog.accept();
                EXPECT_TRUE(dialog.isVisible()); // The client file is missing.
                Type(dialog, "pdmGoogleClient", client);
            }
            auto* choose = dialog.findChild<QCheckBox*>(QStringLiteral("pdmOtherVault"));
            EXPECT_EQ(choose->isVisible(), !first);
            choose->setChecked(other);
            dialog.accept();
        });
        Click("pdmConnectButton");
    };
    connect(true, false);
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmDriveVaultDialog"));
        EXPECT_EQ(dialog.findChild<QComboBox*>(QStringLiteral("pdmVaults"))->count(), 1); // Only a new one
        Type(dialog, "pdmVaultName", QStringLiteral("Garage"));
        dialog.accept();
    });
    ASSERT_TRUE(QTest::qWaitFor([this]() { return Page().IsConnected() && Page().IsIdle(); }, 20000)) << Error();
    EXPECT_EQ(browser.visits, 1);
    EXPECT_EQ(google.Count("spark3dVault", "1"), 1);
    EXPECT_FALSE(Button("pdmUsersButton")->isEnabled()); // Only a server has users.

    AddPart(QStringLiteral("housing.SPARK"), false);
    ASSERT_EQ(Table()->rowCount(), 1) << Error();
    EXPECT_EQ(Text("pdmTable", 0, 0), "housing.SPARK");
    EXPECT_TRUE(QFile::exists(folder.filePath(QStringLiteral("copies/Garage/housing.SPARK"))));
    EXPECT_EQ(google.Count("spark3d", "content"), 1);
    SelectFile(QStringLiteral("housing.SPARK"));
    Click("pdmCheckOutButton");
    Settle();
    EXPECT_EQ(Text("pdmTable", 0, 6), "ada");

    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmServerInfo"));
        EXPECT_TRUE(dialog.findChild<QLabel*>(QStringLiteral("pdmServerText"))->text().contains(QStringLiteral("someone@example.com")));
        EXPECT_EQ(dialog.findChild<QPushButton*>(QStringLiteral("pdmChangePassword")), nullptr);
        dialog.findChild<QPushButton*>(QStringLiteral("pdmDisconnect"))->click();
    });
    Click("pdmServerInfoButton");
    Settle();
    EXPECT_FALSE(Page().IsConnected());

    // The next time neither the browser nor the choice is needed.
    connect(false, false);
    ASSERT_TRUE(QTest::qWaitFor([this]() { return Page().IsConnected() && Page().IsIdle(); }, 20000)) << Error();
    EXPECT_EQ(browser.visits, 1);
    EXPECT_EQ(Table()->rowCount(), 1);

    Next<QDialog>([](QDialog& dialog) { dialog.findChild<QPushButton*>(QStringLiteral("pdmSignOutGoogle"))->click(); });
    Click("pdmServerInfoButton");
    Settle();
    // This time with a code, as on a tablet.
    qputenv("SPARK3D_GOOGLE_CODE", "1");
    connect(false, true);
    const auto takeFirst = [](QDialog& dialog) {
        auto* vaults = dialog.findChild<QComboBox*>(QStringLiteral("pdmVaults"));
        ASSERT_NE(vaults, nullptr);
        EXPECT_EQ(vaults->count(), 2);
        EXPECT_TRUE(vaults->currentText().startsWith(QStringLiteral("Garage")));
        dialog.accept();
    };
    Next<QDialog>([this, &google, &browser, takeFirst](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmCodeDialog"));
        EXPECT_EQ(dialog.findChild<QLabel*>(QStringLiteral("pdmGoogleCode"))->text(), QStringLiteral("ABCD-EFGH"));
        dialog.accept();
        EXPECT_TRUE(dialog.isVisible()); // Until Google answers
        EXPECT_EQ(browser.visits, 2);
        QObject::connect(&dialog, &QObject::destroyed, &workspace, [this, takeFirst]() { Next<QDialog>(takeFirst); });
        google.AnswerCode(true);
    });
    ASSERT_TRUE(QTest::qWaitFor([this]() { return Page().IsConnected() && Page().IsIdle(); }, 20000)) << Error();
    qunsetenv("SPARK3D_GOOGLE_CODE");
    // Nothing secret is in the settings.
    QFile settings(QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SPARK3D"), QStringLiteral("Google Drive")).fileName());
    ASSERT_TRUE(settings.open(QIODevice::ReadOnly));
    const QByteArray stored = settings.readAll();
    EXPECT_TRUE(stored.contains("an id"));
    EXPECT_FALSE(stored.contains("not a secret"));
    EXPECT_FALSE(stored.contains("lasting"));
    qunsetenv("SPARK3D_GOOGLE_STAND_IN");
}

TEST_F(DesktopPdmTest, OffersOnlyConnectUntilConnected) {
    EXPECT_TRUE(Button("pdmConnectButton")->isEnabled());
    EXPECT_FALSE(Button("pdmCheckOutButton")->isEnabled());
    Next<QMessageBox>([](QMessageBox& box) { box.button(QMessageBox::Yes)->click(); });
    Connect(QStringLiteral("ada"), QStringLiteral("wrong password"));
    EXPECT_FALSE(Page().IsConnected());
    EXPECT_NE(Error().find("password"), std::string::npos) << Error();

    // Only the password has to be typed again.
    Next<QDialog>([this](QDialog& dialog) {
        const auto text = [&](const char* name) { return dialog.findChild<QLineEdit*>(QString::fromLatin1(name))->text(); };
        EXPECT_EQ(text("pdmServer"), QStringLiteral("127.0.0.1:%1").arg(server->Port()));
        EXPECT_EQ(text("pdmUser"), QStringLiteral("ada"));
        EXPECT_EQ(QDir::fromNativeSeparators(text("pdmFolder")), folder.filePath(QStringLiteral("copies")));
        EXPECT_TRUE(text("pdmPassword").isEmpty());
        Type(dialog, "pdmPassword", QStringLiteral("correct horse"));
        dialog.accept();
    });
    Click("pdmConnectButton");
    Settle();
    EXPECT_TRUE(Page().IsConnected()) << Error();
}

TEST_F(DesktopPdmTest, TheVaultOpensFromTheHomePage) {
    auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    auto* home = workspace.findChild<QWidget*>(QStringLiteral("homePage"));
    auto* browser = workspace.findChild<QWidget*>(QStringLiteral("browserDock"));
    ASSERT_NE(browser, nullptr);
    const auto onTop = [&]() {
        auto* under = Page().parentWidget();
        const QWidget* seen = under->childAt(under->rect().center());
        return seen && (seen == &Page() || Page().isAncestorOf(seen));
    };
    const int pdm = ribbon->count() - 1;
    Connect();
    AddPart(QStringLiteral("bracket.SPARK"), true);
    Edit();

    Click("homeTab");
    ASSERT_TRUE(ribbon->isTabVisible(pdm));
    EXPECT_TRUE(home->isVisible());
    EXPECT_FALSE(Page().isVisible());
    EXPECT_FALSE(browser->isVisible());
    ribbon->setCurrentIndex(pdm);
    Settle();
    EXPECT_TRUE(onTop());
    EXPECT_FALSE(Button("pdmAddDocumentButton")->isEnabled()) << "no document is shown";

    // Checking in saves the document behind it, and the vault stays in view.
    SelectFile(QStringLiteral("bracket.SPARK"));
    NextCheckIn(QStringLiteral("Added a foot"), false);
    Click("pdmCheckInButton");
    Settle();
    EXPECT_EQ(Error(), "");
    EXPECT_EQ(Text("pdmTable", 0, 3), "2");
    EXPECT_TRUE(onTop());

    // Home, and the other tab, bring the Home page back.
    Click("homeTab");
    EXPECT_FALSE(Page().isVisible());
    EXPECT_TRUE(home->isVisible());
    EXPECT_FALSE(browser->isVisible());

    // Opening a file from there shows the model.
    ribbon->setCurrentIndex(pdm);
    SelectFile(QStringLiteral("bracket.SPARK"));
    Click("pdmOpenButton");
    Settle();
    QApplication::processEvents();
    EXPECT_FALSE(home->isVisible());
    EXPECT_FALSE(Page().isVisible());
    EXPECT_TRUE(browser->isVisible());
    EXPECT_EQ(session.ListBodies().size(), 2u);
    ribbon->setCurrentIndex(pdm);
    Settle();
    EXPECT_TRUE(Button("pdmAddDocumentButton")->isEnabled());
}

TEST_F(DesktopPdmTest, TracksVersionsOfTheOpenDocument) {
    Connect();
    ASSERT_TRUE(Page().IsConnected()) << Error();
    AddPart(QStringLiteral("bracket.SPARK"), true);
    ASSERT_EQ(Table()->rowCount(), 1) << Error();
    EXPECT_EQ(Text("pdmTable", 0, 3), "1");
    EXPECT_EQ(Text("pdmTable", 0, 6), "ada");
    ASSERT_TRUE(QFile::exists(Copy("bracket.SPARK")));

    // The document is the copy now, so checking in saves it first.
    Edit();
    SelectFile(QStringLiteral("bracket.SPARK"));
    NextCheckIn(QStringLiteral("Added a foot"), false);
    Click("pdmCheckInButton");
    Settle();
    EXPECT_EQ(Error(), "");
    EXPECT_EQ(Text("pdmTable", 0, 3), "2");
    EXPECT_EQ(Text("pdmTable", 0, 6), "");
    EXPECT_EQ(Text("pdmTable", 0, 7), "Up to date");
    ASSERT_EQ(Table("pdmVersions")->rowCount(), 2);
    EXPECT_EQ(Text("pdmVersions", 0, 5), "Added a foot");

    // Without changes there is no new version, and the user is told so.
    Click("pdmCheckOutButton");
    Settle();
    QString told;
    const auto listening = QObject::connect(&Page(), &PdmPage::Message, [&](const QString& text) { told = text; });
    NextCheckIn(QStringLiteral("Nothing new"), false);
    Click("pdmCheckInButton");
    Settle();
    QObject::disconnect(listening);
    EXPECT_EQ(told, QStringLiteral("Checked in 1 file. No changes, so no new version and no comment: bracket.SPARK."));
    EXPECT_EQ(Text("pdmTable", 0, 3), "2");
    EXPECT_EQ(Text("pdmTable", 0, 6), "");

    // The old version comes back into the 3D view.
    EXPECT_EQ(session.ListBodies().size(), 2u);
    Next<QInputDialog>([](QInputDialog& dialog) {
        dialog.setTextValue(dialog.comboBoxItems().back());
        dialog.accept();
    });
    Click("pdmGetVersionButton");
    Settle();
    EXPECT_EQ(session.ListBodies().size(), 1u);
    EXPECT_EQ(Text("pdmTable", 0, 7), "Older version");
    Click("pdmGetLatestButton");
    Settle();
    EXPECT_EQ(session.ListBodies().size(), 2u);
}

TEST_F(DesktopPdmTest, TabletWorksInAWindowOfItsOwn) {
    workspace.UseByTouch(true);
    Click("pdmConnectButton"); // In Tablet mode, this only opens the window.
    auto* window = workspace.window()->findChild<QWidget*>(QStringLiteral("pdmTouchWindow"));
    ASSERT_NE(window, nullptr);
    EXPECT_TRUE(window->isVisible());
    EXPECT_TRUE(window->isAncestorOf(&Page()));
    const auto button = [window](const char* name) { return window->findChild<QToolButton*>(QString::fromLatin1(name)); };
    EXPECT_FALSE(button("pdmTouchCheckOut")->isEnabled());

    Next<QDialog>([this](QDialog& dialog) {
        Type(dialog, "pdmServer", QStringLiteral("127.0.0.1:%1").arg(server->Port()));
        Type(dialog, "pdmUser", QStringLiteral("ada"));
        Type(dialog, "pdmPassword", QStringLiteral("correct horse"));
        Type(dialog, "pdmFolder", folder.filePath(QStringLiteral("copies")));
        Next<QMessageBox>([](QMessageBox& box) { box.button(QMessageBox::Yes)->click(); });
        dialog.accept();
    });
    button("pdmTouchConnect")->click();
    Settle();
    ASSERT_TRUE(Page().IsConnected()) << Error();

    AddBox(10, 20, 30);
    NextNewFile(QStringLiteral("bracket"), QStringLiteral("First"), false);
    button("pdmTouchAdd")->click();
    Settle();
    ASSERT_EQ(vault->FilesIn(0).size(), 1u) << Error();

    // One tap selects, and opening shows the model again.
    auto* table = window->findChild<QTableWidget*>(QStringLiteral("pdmTable"));
    ASSERT_NE(table, nullptr);
    table->clearSelection();
    QTest::mouseClick(table->viewport(), Qt::LeftButton, {}, table->visualItemRect(table->item(0, 0)).center());
    Settle();
    EXPECT_TRUE(button("pdmTouchCheckOut")->isEnabled());
    button("pdmTouchCheckOut")->click();
    Settle();
    EXPECT_EQ(vault->FilesIn(0).front().checkedOutBy, "ada") << Error();
    button("pdmTouchOpen")->click();
    Settle();
    EXPECT_FALSE(window->isVisible()) << Error();
    EXPECT_EQ(session.ListBodies().size(), 1u);

    // Desktop mode gets the page back.
    workspace.UseByTouch(false);
    EXPECT_FALSE(window->isAncestorOf(&Page()));
    EXPECT_TRUE(workspace.isAncestorOf(&Page()));
}

TEST_F(DesktopPdmTest, SaveAsksForTheCheckOut) {
    Connect();
    AddPart(QStringLiteral("bracket.SPARK"), false);
    ASSERT_EQ(Table()->rowCount(), 1) << Error();
    Edit();
    Next<QMessageBox>([](QMessageBox& box) {
        EXPECT_EQ(box.objectName(), QStringLiteral("pdmSaveGuard"));
        box.button(QMessageBox::Cancel)->click();
    });
    Run("file.save");
    EXPECT_TRUE(title.ends_with("*")) << title;
    const auto checkOut = [](QMessageBox& box) { box.findChild<QPushButton*>(QStringLiteral("pdmCheckOutAndSave"))->click(); };

    // The same user has it on another device. The message says so where the user is.
    const pdm::Vault::User ada{"ada", pdm::Role::Administrator};
    const auto part = vault->FilesIn(0).front().id;
    vault->CheckOut(ada, {part}, "tablet");
    Next<QMessageBox>(checkOut);
    Next<QMessageBox>([](QMessageBox& box) {
        EXPECT_TRUE(box.text().contains(QStringLiteral("bracket.SPARK was not saved"))) << box.text().toStdString();
        EXPECT_TRUE(box.text().contains(QStringLiteral("on the computer tablet"))) << box.text().toStdString();
        box.accept();
    });
    Run("file.save");
    Settle();
    EXPECT_TRUE(title.ends_with("*")) << title;
    vault->UndoCheckOut(ada, {part});

    Next<QMessageBox>(checkOut);
    Run("file.save");
    Settle();
    EXPECT_FALSE(title.ends_with("*")) << title << Error();
    EXPECT_EQ(Text("pdmTable", 0, 6), "ada");
    EXPECT_EQ(Text("pdmTable", 0, 7), "Changed, not checked in");

    // Undoing drops the saved change, in the 3D view too.
    SelectFile(QStringLiteral("bracket.SPARK"));
    Answer(QMessageBox::Yes);
    Click("pdmUndoCheckOutButton");
    Settle();
    EXPECT_EQ(session.ListBodies().size(), 1u);
    EXPECT_EQ(Text("pdmTable", 0, 6), "");
}

TEST_F(DesktopPdmTest, TheRightMouseButtonOffersWhatCanBeDone) {
    Connect();
    AddPart(QStringLiteral("bracket.SPARK"), false);
    auto* table = Table();
    ASSERT_GE(table->rowCount(), 1) << Error();
    SelectFile(QStringLiteral("bracket.SPARK"));
    emit table->customContextMenuRequested(table->visualItemRect(table->item(0, 0)).center());
    auto* menu = table->viewport()->findChild<QMenu*>(QStringLiteral("pdmFileMenu"));
    ASSERT_NE(menu, nullptr);
    EXPECT_NE(menu->findChild<QAction*>(QStringLiteral("pdmMenuOpen")), nullptr);
    EXPECT_NE(menu->findChild<QAction*>(QStringLiteral("pdmMenuRename")), nullptr);
    EXPECT_EQ(menu->findChild<QAction*>(QStringLiteral("pdmMenuRestore")), nullptr) << "nothing is deleted";
    menu->close();
}

TEST_F(DesktopPdmTest, SaveOffersTheVaultForANewDocument) {
    Connect();
    const pdm::Vault::User ada{"ada", pdm::Role::Administrator};
    vault->AddFolder(ada, 0, "Brackets");
    Click("pdmRefreshButton");
    Settle();
    AddBox(10, 20, 30);
    const auto choose = [](const char* button) {
        return [button](QMessageBox& box) {
            ASSERT_EQ(box.objectName(), QStringLiteral("pdmSaveWhere"));
            box.findChild<QPushButton*>(QString::fromLatin1(button))->click();
        };
    };
    // Changing one's mind saves nothing.
    Next<QMessageBox>([](QMessageBox& box) { box.button(QMessageBox::Cancel)->click(); });
    Run("file.save");
    EXPECT_TRUE(title.ends_with("*")) << title;

    Next<QMessageBox>(choose("pdmSaveInVault"));
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmNewFileDialog"));
        auto* place = dialog.findChild<QComboBox*>(QStringLiteral("pdmNewFolder"));
        ASSERT_EQ(place->count(), 2);
        place->setCurrentIndex(1);
        auto* message = dialog.findChild<QLabel*>(QStringLiteral("pdmDialogMessage"));
        Type(dialog, "pdmNewName", QStringLiteral("a/b"));
        dialog.accept();
        ASSERT_TRUE(dialog.isVisible());
        EXPECT_FALSE(message->text().isEmpty());
        Type(dialog, "pdmNewName", QStringLiteral("bracket"));
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QStringLiteral("/pdm-new-file.png"));
        }
        dialog.accept();
        ASSERT_FALSE(dialog.isVisible()) << Describe(dialog);
    });
    Run("file.save");
    Settle();
    EXPECT_FALSE(title.ends_with("*")) << title << Error();
    EXPECT_TRUE(QFileInfo::exists(Copy("Brackets/bracket.SPARK")));
    auto files = vault->FilesAt({"Brackets/bracket.SPARK"});
    ASSERT_EQ(files.size(), 1u) << Error();
    EXPECT_EQ(files.front().version, 1);
    EXPECT_EQ(files.front().checkedOutBy, "ada") << "it can be changed further at once";

    // From now on it is an ordinary file of the vault.
    Edit();
    Run("file.save");
    EXPECT_FALSE(title.ends_with("*")) << title << Error();

    // A name that the vault has is refused, also when the file is not on this computer.
    ASSERT_TRUE(QFile::rename(Copy("Brackets/bracket.SPARK"), Copy("Brackets/away.SPARK")));
    Run("file.new");
    AddBox(1, 2, 3);
    Next<QMessageBox>(choose("pdmSaveInVault"));
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmNewFileDialog"));
        dialog.findChild<QComboBox*>(QStringLiteral("pdmNewFolder"))->setCurrentIndex(1);
        Type(dialog, "pdmNewName", QStringLiteral("Bracket"));
        dialog.accept();
        ASSERT_TRUE(dialog.isVisible());
        const QString message = dialog.findChild<QLabel*>(QStringLiteral("pdmDialogMessage"))->text();
        EXPECT_TRUE(message.contains(QStringLiteral("already"))) << message.toStdString();
        dialog.reject();
    });
    Run("file.save");
    EXPECT_TRUE(title.ends_with("*")) << title;

    // The other choice is the save dialog as before.
    Next<QMessageBox>(choose("pdmSaveInFolder"));
    Next<QFileDialog>([this](QFileDialog& dialog) {
        NameFile(dialog, folder.filePath(QStringLiteral("own.SPARK")));
        static_cast<QDialog&>(dialog).accept();
    });
    Run("file.save");
    EXPECT_TRUE(QFileInfo::exists(folder.filePath(QStringLiteral("own.SPARK")))) << Error();

    // The next new file belongs where the open one lies, whatever folder the Spark Vault tab shows.
    Run("file.new");
    AddBox(1, 2, 3);
    Next<QMessageBox>(choose("pdmSaveInVault"));
    Next<QDialog>([](QDialog& dialog) {
        EXPECT_EQ(dialog.findChild<QComboBox*>(QStringLiteral("pdmNewFolder"))->currentData().toString(), QStringLiteral("Brackets"));
        dialog.reject();
    });
    Run("file.save");

    // An assembly with a part from elsewhere is saved beside it, and then goes in with the part.
    Run("file.new");
    spark3d::document::FeatureNode placed;
    placed.type = spark3d::document::FeatureType::Component;
    placed.name = "own:1";
    placed.componentFile = spark3d::document::ComponentFileName(folder.filePath(QStringLiteral("own.SPARK")).toStdString());
    spark3d::document::ComponentLibrary library;
    placed.component = library.Load(placed.componentFile);
    ASSERT_TRUE(session.AddFeature(placed).ok);
    Next<QMessageBox>([](QMessageBox& box) {
        EXPECT_TRUE(box.informativeText().contains(QStringLiteral("not in the vault yet"))) << box.informativeText().toStdString();
        box.findChild<QPushButton*>(QStringLiteral("pdmSaveInFolder"))->click();
    });
    Next<QFileDialog>([this](QFileDialog& dialog) {
        NameFile(dialog, folder.filePath(QStringLiteral("pair.SPARK")));
        static_cast<QDialog&>(dialog).accept();
    });
    Run("file.save");
    EXPECT_TRUE(QFileInfo::exists(folder.filePath(QStringLiteral("pair.SPARK")))) << Error();
}

TEST_F(DesktopPdmTest, TheFirstNewFileBelongsBesideTheOpenOne) {
    vault->AddFolder({"ada", pdm::Role::Administrator}, 0, "Brackets");
    Connect();
    EXPECT_FALSE(Page().Root().contains(QLatin1Char('\\'))) << Page().Root().toStdString(); // Names of files are compared with it.
    AddBox(10, 20, 30);
    ASSERT_TRUE(QDir().mkpath(Copy("Brackets")));
    Next<QMessageBox>([](QMessageBox& box) { box.findChild<QPushButton*>(QStringLiteral("pdmSaveInFolder"))->click(); });
    Next<QFileDialog>([this](QFileDialog& dialog) {
        NameFile(dialog, Copy("Brackets/cover.SPARK"));
        static_cast<QDialog&>(dialog).accept();
    });
    Run("file.save");
    ASSERT_TRUE(QFileInfo::exists(Copy("Brackets/cover.SPARK"))) << Error();

    // Nothing was saved into the vault's folders from its own window yet.
    Run("file.new");
    AddBox(1, 2, 3);
    Next<QMessageBox>([](QMessageBox& box) { box.findChild<QPushButton*>(QStringLiteral("pdmSaveInVault"))->click(); });
    Next<QDialog>([](QDialog& dialog) {
        EXPECT_EQ(dialog.findChild<QComboBox*>(QStringLiteral("pdmNewFolder"))->currentData().toString(), QStringLiteral("Brackets"));
        dialog.reject();
    });
    Run("file.save");
}

TEST_F(DesktopPdmTest, SaveConnectsToAVaultThatWasUsedBefore) {
    Connect();
    Next<QMessageBox>([](QMessageBox& box) { box.button(QMessageBox::Yes)->click(); }); // Leave the vault
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmConnectDialog"));
        dialog.reject();
    });
    Click("pdmConnectButton");
    Settle();
    AddBox(10, 20, 30);
    Next<QMessageBox>([](QMessageBox& box) {
        ASSERT_EQ(box.objectName(), QStringLiteral("pdmSaveWhere"));
        EXPECT_TRUE(box.informativeText().contains(QStringLiteral("not connected"))) << box.informativeText().toStdString();
        box.findChild<QPushButton*>(QStringLiteral("pdmSaveInVault"))->click();
    });
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmConnectDialog"));
        Type(dialog, "pdmPassword", QStringLiteral("correct horse"));
        dialog.accept();
    });
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmNewFileDialog")) << "it goes on once the vault is there";
        Type(dialog, "pdmNewName", QStringLiteral("later"));
        dialog.accept();
    });
    Run("file.save");
    Settle();
    QTRY_VERIFY_WITH_TIMEOUT(!vault->FilesAt({"later.SPARK"}).empty(), 10000);
    Settle();
    EXPECT_FALSE(title.ends_with("*")) << title << Error();

    // Save As offers it too, for a copy with another name.
    Next<QMessageBox>([](QMessageBox& box) {
        ASSERT_EQ(box.objectName(), QStringLiteral("pdmSaveWhere"));
        box.findChild<QPushButton*>(QStringLiteral("pdmSaveInVault"))->click();
    });
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmNewFileDialog"));
        Type(dialog, "pdmNewName", QStringLiteral("copy"));
        dialog.accept();
    });
    Run("file.save_as");
    Settle();
    EXPECT_EQ(vault->FilesAt({"copy.SPARK"}).size(), 1u) << Error();
}

TEST_F(DesktopPdmTest, NeverReplacesUnsavedChanges) {
    Connect();
    AddPart(QStringLiteral("bracket.SPARK"), false);
    SelectFile(QStringLiteral("bracket.SPARK"));
    // Someone else makes version 2 elsewhere.
    const pdm::Vault::User ben{"ben", pdm::Role::Editor};
    const auto file = vault->FilesIn(0).front();
    vault->CheckOut(ben, {file.id}, "elsewhere");
    const QByteArray text("another model");
    const std::string other = QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex().toStdString();
    const auto upload = vault->IncomingFolder() / "other";
    {
        QFile written(QString::fromStdU16String(upload.u16string()));
        ASSERT_TRUE(written.open(QIODevice::WriteOnly));
        written.write(text);
    }
    vault->AcceptContent(upload, other);
    pdm::Commit commit;
    commit.computer = "elsewhere";
    commit.items = {{file.id, 1, file.path, other, {}, {}}};
    vault->CommitFiles(ben, commit);
    Edit();
    Click("pdmCheckOutButton");
    Settle();
    EXPECT_NE(Error().find("not saved"), std::string::npos) << Error();
    EXPECT_EQ(session.ListBodies().size(), 2u);
    EXPECT_EQ(vault->FilesIn(0).front().checkedOutBy, ""); // Nothing stays reserved.
    Next<QMessageBox>([](QMessageBox& box) { box.findChild<QPushButton*>(QStringLiteral("pdmCheckOutAndSave"))->click(); });
    Next<QMessageBox>([](QMessageBox& box) {
        EXPECT_TRUE(box.text().contains(QStringLiteral("another version"))) << box.text().toStdString();
        box.accept();
    });
    Run("file.save");
    EXPECT_TRUE(title.ends_with("*")) << title;
    EXPECT_NE(Error().find("another version"), std::string::npos) << Error();
}

TEST_F(DesktopPdmTest, WorksWithDocumentsInOtherTabs) {
    const auto toPdm = [this]() {
        auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        ribbon->setCurrentIndex(ribbon->count() - 1);
        Settle();
    };
    const auto tab = [this](const QString& text) -> QToolButton* {
        for (auto* button : workspace.findChildren<QToolButton*>()) {
            if (button->text().startsWith(text) && button->objectName().endsWith(QStringLiteral("ocumentTab"))) {
                return button;
            }
        }
        return nullptr;
    };
    Connect();
    AddPart(QStringLiteral("bracket.SPARK"), true);
    Edit();
    Run("file.new"); // The changed bracket goes to a tab in the background.
    AddBox(1, 1, 1);
    ASSERT_TRUE(tab(QStringLiteral("bracket *"))) << title;

    // Checking in saves it there, and the shown document stays.
    toPdm();
    SelectFile(QStringLiteral("bracket.SPARK"));
    NextCheckIn(QStringLiteral("Added a foot"), true);
    Click("pdmCheckInButton");
    Settle();
    EXPECT_EQ(Error(), "");
    EXPECT_EQ(Text("pdmTable", 0, 3), "2");
    EXPECT_FALSE(tab(QStringLiteral("bracket *")));
    EXPECT_EQ(session.ListBodies().size(), 1u);
    EXPECT_TRUE(title.ends_with("*")) << title;

    // Its tab leaves the PDM page. Undoing the check-out drops its changes, but not those of the other.
    ASSERT_TRUE(tab(QStringLiteral("bracket")));
    tab(QStringLiteral("bracket"))->click();
    QApplication::processEvents();
    EXPECT_FALSE(Page().isVisible());
    EXPECT_EQ(session.ListBodies().size(), 2u);
    AddBox(2, 2, 2, {90, 0, 0});
    ASSERT_TRUE(tab(QStringLiteral("Part")));
    tab(QStringLiteral("Part"))->click();
    QApplication::processEvents();
    toPdm();
    SelectFile(QStringLiteral("bracket.SPARK"));
    Answer(QMessageBox::Yes);
    Click("pdmUndoCheckOutButton");
    Settle();
    EXPECT_EQ(session.ListBodies().size(), 1u);
    EXPECT_TRUE(title.ends_with("*")) << title;
    // The file did not change since the check-in, so the tab may keep its unsaved box or not. It must be there.
    ASSERT_TRUE(tab(QStringLiteral("bracket")));
}

TEST_F(DesktopPdmTest, ReleasesAndRevises) {
    Connect();
    AddPart(QStringLiteral("bracket.SPARK"), false);
    for (const auto& [button, state] : {std::pair{"pdmToReviewButton", "In Review"}, {"pdmReleaseButton", "Released"}, {"pdmNewRevisionButton", "In Work"}}) {
        SelectFile(QStringLiteral("bracket.SPARK"));
        NextText(QStringLiteral("Checked"));
        Click(QString::fromLatin1(button));
        Settle();
        EXPECT_EQ(Text("pdmTable", 0, 5), state) << Error();
        EXPECT_EQ(Button("pdmCheckOutButton")->isEnabled(), std::string(state) == "In Work");
    }
    EXPECT_EQ(Text("pdmTable", 0, 4), "B");
}

TEST_F(DesktopPdmTest, PlacesAPartAndAddsTheAssemblyWithIt) {
    Connect();
    AddPart(QStringLiteral("bracket.SPARK"), false);
    Run("file.new");
    EXPECT_FALSE(Page().isVisible()); // Shows the new document
    auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    ribbon->setCurrentIndex(ribbon->count() - 1);
    Settle();
    SelectFile(QStringLiteral("bracket.SPARK"));
    bool placed = false;
    NextPanel([&](QDialog& panel) {
        panel.accept();
        ASSERT_FALSE(panel.isVisible()) << Describe(panel);
        placed = true;
    });
    Click("pdmPlaceButton");
    ASSERT_TRUE(QTest::qWaitFor([&]() { return placed && !session.ListBodies().empty(); }, 20000)) << Error();
    Settle();

    NextNewFile(QStringLiteral("frame"), QStringLiteral("Assembly"), false);
    Click("pdmAddDocumentButton");
    Settle();
    ASSERT_EQ(Table()->rowCount(), 2) << Error();
    SelectFile(QStringLiteral("frame.SPARK"));
    ASSERT_EQ(Table("pdmUses")->rowCount(), 1);
    EXPECT_EQ(Text("pdmUses", 0, 0), "bracket.SPARK");
    EXPECT_EQ(Property(QStringLiteral("Path in the vault")), QStringLiteral("frame.SPARK"));
    EXPECT_EQ(Property(QStringLiteral("File on this device")), QDir::toNativeSeparators(Copy("frame.SPARK")));
    EXPECT_EQ(Property(QStringLiteral("Uses bracket.SPARK")), QDir::toNativeSeparators(Copy("bracket.SPARK")));

    // The list says what is what, and the preview shows the selected file, or the one under the pointer.
    EXPECT_EQ(Text("pdmTable", 0, 1), "Part");
    EXPECT_EQ(Text("pdmTable", 1, 1), "Assembly");
    auto* preview = workspace.findChild<PdmPreview*>();
    const auto shows = [&](const QString& name) {
        return QTest::qWaitFor([&]() { return preview->Name() == name && !preview->Picture().isNull(); }, 20000);
    };
    ASSERT_TRUE(shows(QStringLiteral("frame.SPARK"))) << preview->Text().toStdString();
    if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
        workspace.grab().save(pictures + QStringLiteral("/pdm-preview.png"));
    }
    auto* list = Table();
    QTest::mouseMove(list->viewport(), list->visualItemRect(list->item(0, 0)).center());
    ASSERT_TRUE(shows(QStringLiteral("bracket.SPARK"))) << preview->Text().toStdString();
    EXPECT_EQ(Table("pdmUses")->rowCount(), 1) << "the other file stays selected";
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(list->viewport(), &leave);
    EXPECT_TRUE(shows(QStringLiteral("frame.SPARK")));
}

TEST_F(DesktopPdmTest, PreviewsDrawingsAndPicturesAndSaysWhenItCannot) {
    AddBox(10, 20, 30);
    const auto model = folder.filePath(QStringLiteral("box.SPARK"));
    PickFile(model);
    Run("file.save_as");
    QString problem;
    const QImage box = PreviewOf(PathIn("box.SPARK"), 100, problem);
    ASSERT_EQ(box.size(), QSize(100, 100)) << problem.toStdString();
    EXPECT_EQ(box.pixelColor(1, 1).alpha(), 0) << "beside the model";
    EXPECT_EQ(box.pixelColor(50, 50).alpha(), 255);
    EXPECT_NE(box.pixelColor(35, 60), box.pixelColor(62, 60)) << "two sides in different light";

    QImage wide(400, 100, QImage::Format_RGB32);
    wide.fill(Qt::red);
    ASSERT_TRUE(wide.save(folder.filePath(QStringLiteral("photo.png"))));
    EXPECT_EQ(PreviewOf(PathIn("photo.png"), 100, problem).size(), QSize(100, 25));

    EXPECT_TRUE(HasPreview(QStringLiteral("Sheet.SPARK3DDRAW")));
    EXPECT_FALSE(HasPreview(QStringLiteral("notes.docx")));
    QFile damaged(folder.filePath(QStringLiteral("damaged.SPARK")));
    ASSERT_TRUE(damaged.open(QIODevice::WriteOnly) && damaged.write("nothing") == 7);
    damaged.close();
    problem.clear();
    EXPECT_TRUE(PreviewOf(PathIn("damaged.SPARK"), 100, problem).isNull());
    EXPECT_FALSE(problem.isEmpty());
}

TEST_F(DesktopPdmTest, AwaitedDialogsAreAnsweredInTheOrderAskedFor) {
    std::vector<std::string> answered;
    // The second waits while the file dialog is open, which is a QDialog too.
    Next<QFileDialog>([&](QFileDialog& dialog) {
        answered.push_back("file");
        static_cast<QDialog&>(dialog).reject();
    });
    Next<QDialog>([&](QDialog& dialog) {
        answered.push_back(dialog.objectName().toStdString());
        // One that is asked for meanwhile comes before the last.
        Next<QMessageBox>([&](QMessageBox& box) {
            answered.push_back("box");
            box.button(QMessageBox::Ok)->click();
        });
        QMessageBox::information(&dialog, QStringLiteral("Inside"), QStringLiteral("Opened by the second"));
        dialog.accept();
    });
    Next<QDialog>([&](QDialog& dialog) {
        answered.push_back(dialog.objectName().toStdString());
        dialog.accept();
    });
    QFileDialog file(&workspace);
    file.exec();
    for (const char* name : {"second", "third"}) {
        QDialog dialog(&workspace);
        dialog.setObjectName(QString::fromLatin1(name));
        dialog.exec();
    }
    EXPECT_EQ(answered, (std::vector<std::string>{"file", "second", "box", "third"}));
}

TEST_F(DesktopPdmTest, SharesTheViewWithoutItsHiddenBodies) {
    AddBox(10, 20, 30);
    AddBox(5, 5, 5, {50, 0, 0});
    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 2U);
    Select(bodies[1].id);
    Run("view.hide");
    Connect();
    Next<QDialog>([this](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmShareDialog"));
        Type(dialog, "pdmViewName", QStringLiteral("Bracket"));
        Next<QDialog>([this](QDialog& views) {
            ASSERT_EQ(views.objectName(), QStringLiteral("pdmViewsDialog"));
            auto* table = views.findChild<QTableWidget*>(QStringLiteral("pdmViews"));
            ASSERT_TRUE(QTest::qWaitFor([&]() { return table->rowCount() == 1; }, 20000));
            EXPECT_EQ(table->item(0, 0)->text(), QStringLiteral("Bracket"));
            const auto shared = vault->SharedViews({"ada", pdm::Role::Administrator});
            ASSERT_EQ(shared.size(), 1U);
            EXPECT_EQ(views.findChild<QLineEdit*>(QStringLiteral("pdmViewLink"))->text(),
                      QStringLiteral("https://127.0.0.1:%1/view/%2").arg(server->Port()).arg(QString::fromStdString(shared[0].token)));
            QFile file(QString::fromStdU16String(vault->SharedViewPath(shared[0].token).u16string()));
            ASSERT_TRUE(file.open(QIODevice::ReadOnly));
            const QByteArray data = file.readAll();
            ASSERT_TRUE(data.startsWith("S3DVIEW1"));
            const auto length = qFromLittleEndian<quint32>(data.constData() + 8);
            const auto about = QJsonDocument::fromJson(data.mid(12, length)).object();
            const auto parts = about.value(QLatin1String("parts")).toArray();
            ASSERT_EQ(parts.size(), 1) << "the hidden body stays private";
            EXPECT_NEAR(about.value(QLatin1String("center")).toArray().at(2).toDouble(), 15.0, 1e-3);
            EXPECT_NEAR(about.value(QLatin1String("radius")).toDouble(), std::sqrt(1400.0) / 2.0, 1e-3);
            const auto numbers = parts.at(0).toObject().value(QLatin1String("data")).toArray();
            EXPECT_EQ(numbers.at(2).toArray().at(1).toInt(), 36) << "corners of 12 triangles";
            EXPECT_EQ(numbers.at(3).toArray().at(1).toInt(), 72) << "ends of 12 edges";
            EXPECT_EQ(data.size(), 12 + length + numbers.at(3).toArray().at(0).toInt() + 72 * 4);
            views.reject();
        });
        dialog.accept();
    });
    Click("pdmShareViewButton");
    Settle();
    ASSERT_TRUE(QTest::qWaitFor([this]() { return awaited.empty(); }, 20000));
    EXPECT_EQ(Error(), "");
}

TEST_F(DesktopPdmTest, AnEndedViewCanStillBeDeleted) {
    Connect();
    const std::string content(64, 'a');
    std::filesystem::create_directories(vault->ContentPath(content).parent_path());
    QFile model(QString::fromStdU16String(vault->ContentPath(content).u16string()));
    ASSERT_TRUE(model.open(QIODevice::WriteOnly));
    model.write("model");
    model.close();
    const auto view = vault->ShareView({"ada", pdm::Role::Administrator}, "Old bracket", content, 1);
    pdm::Database((vault->Folder() / "vault.db").string()).Run("UPDATE shared_views SET expires = 5 WHERE id = ?", view.id);
    Next<QDialog>([this](QDialog& views) {
        auto* table = views.findChild<QTableWidget*>(QStringLiteral("pdmViews"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return table->rowCount() == 1; }, 20000));
        EXPECT_TRUE(table->item(0, 3)->text().startsWith(QStringLiteral("Ended"))) << table->item(0, 3)->text().toStdString();
        EXPECT_TRUE(views.findChild<QLineEdit*>(QStringLiteral("pdmViewLink"))->text().isEmpty());
        EXPECT_FALSE(views.findChild<QPushButton*>(QStringLiteral("pdmCopyLink"))->isEnabled());
        Next<QMessageBox>([](QMessageBox& box) {
            EXPECT_NE(box.informativeText().indexOf(QStringLiteral("cannot be undone")), -1);
            box.button(QMessageBox::No)->click();
        });
        views.findChild<QPushButton*>(QStringLiteral("pdmDeleteView"))->click();
        EXPECT_EQ(table->rowCount(), 1);
        Next<QMessageBox>([](QMessageBox& box) { box.button(QMessageBox::Yes)->click(); });
        views.findChild<QPushButton*>(QStringLiteral("pdmDeleteView"))->click();
        EXPECT_TRUE(QTest::qWaitFor([&]() { return table->rowCount() == 0; }, 20000));
        views.reject();
    });
    Click("pdmSharedViewsButton");
    EXPECT_FALSE(vault->HasContent(content));
}

TEST_F(DesktopPdmTest, FindsSimilarPartsInAFolderAndInTheVault) {
    using namespace spark3d::document;
    const auto save = [&](const QString& name, double x, double y, double z) {
        DocumentSession other;
        FeatureNode box;
        box.type = FeatureType::Box;
        box.parameters = {{"dx", x}, {"dy", y}, {"dz", z}};
        ASSERT_TRUE(other.AddFeature(box).ok);
        QDir().mkpath(folder.filePath(QStringLiteral("parts/old")));
        const auto saved = SaveDocument(other.ExportState(), PathIn("parts") / name.toStdU16String());
        ASSERT_TRUE(saved.ok) << saved.error;
    };
    save(QStringLiteral("twice.SPARK"), 20, 40, 60);
    save(QStringLiteral("old/turned.SPARK"), 30, 10, 20);
    save(QStringLiteral("rod.SPARK"), 5, 5, 200);
    AddBox(10, 20, 30);

    const auto table = [](QDialog& dialog) { return dialog.findChild<QTableWidget*>(QStringLiteral("similarFiles")); };
    const auto search = [](QDialog& dialog) {
        auto* button = dialog.findChild<QPushButton*>(QStringLiteral("similarSearch"));
        button->click();
        ASSERT_TRUE(QTest::qWaitFor([&]() { return button->text() == QStringLiteral("Search"); }, 60000));
    };
    Next<QDialog>([&](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("findSimilarDialog"));
        Type(dialog, "similarFolder", folder.filePath(QStringLiteral("parts")));
        search(dialog);
        ASSERT_EQ(table(dialog)->rowCount(), 2) << dialog.findChild<QLabel*>(QStringLiteral("similarState"))->text().toStdString();
        QStringList found;
        for (int i = 0; i < 2; ++i) {
            EXPECT_EQ(table(dialog)->item(i, 0)->text(), QStringLiteral("100 %"));
            found << table(dialog)->item(i, 1)->text() + QLatin1Char(' ') + table(dialog)->item(i, 2)->text();
        }
        found.sort();
        EXPECT_EQ(found, QStringList({QStringLiteral("turned.SPARK Same"), QStringLiteral("twice.SPARK 2 times")}));
        dialog.reject();
    });
    Click("findSimilarButton");

    // The same in the vault, which remembers the shapes.
    Connect();
    AddPart(QStringLiteral("first.SPARK"), false);
    ASSERT_EQ(vault->Shapes({".spark"}).size(), 1U);
    EXPECT_TRUE(vault->Shapes({".spark"})[0].shape.empty());
    Run("file.new");
    AddBox(30, 10, 20);
    Next<QDialog>([&](QDialog& dialog) {
        EXPECT_EQ(dialog.findChild<QComboBox*>(QStringLiteral("similarWhere"))->currentText(), QStringLiteral("The vault Workshop"));
        search(dialog);
        ASSERT_EQ(table(dialog)->rowCount(), 1) << dialog.findChild<QLabel*>(QStringLiteral("similarState"))->text().toStdString();
        EXPECT_EQ(table(dialog)->item(0, 1)->text(), QStringLiteral("first.SPARK"));
        table(dialog)->selectRow(0);
        dialog.findChild<QPushButton*>(QStringLiteral("similarOpen"))->click();
    });
    Click("findSimilarButton");
    Settle();
    EXPECT_FALSE(vault->Shapes({".spark"})[0].shape.empty());
    EXPECT_NE(title.find("first"), std::string::npos) << title << Error();
}

TEST_F(DesktopPdmTest, SetsUpAServerOnThisComputer) {
    qputenv("SPARK3D_PDM_SERVER", SPARK3D_PDM_SERVER_PROGRAM);
    QTcpServer finder; // Of a port that nothing uses now
    ASSERT_TRUE(finder.listen(QHostAddress::LocalHost));
    const int port = finder.serverPort();
    finder.close();
    QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SPARK3D"), QStringLiteral("Desktop")).setValue(QStringLiteral("pdm/localPort"), port);
    Next<QDialog>([this](QDialog& dialog) {
        Next<QDialog>([this](QDialog& setUp) {
            ASSERT_EQ(setUp.objectName(), QStringLiteral("pdmServerDialog"));
            Type(setUp, "pdmVaultName", QStringLiteral("My models"));
            Type(setUp, "pdmVaultFolder", folder.filePath(QStringLiteral("own vault")));
            Type(setUp, "pdmFolder", folder.filePath(QStringLiteral("own copies")));
            Type(setUp, "pdmUser", QStringLiteral("cleo"));
            Type(setUp, "pdmPassword", QStringLiteral("a long secret"));
            Type(setUp, "pdmPasswordAgain", QStringLiteral("another secret"));
            setUp.accept();
            EXPECT_TRUE(setUp.isVisible()); // The passwords differ.
            Type(setUp, "pdmPasswordAgain", QStringLiteral("a long secret"));
            setUp.accept();
        });
        dialog.findChild<QPushButton*>(QStringLiteral("pdmSetUp"))->click();
    });
    Click("pdmConnectButton");
    Settle();
    ASSERT_TRUE(Page().IsConnected()) << Error();
    NextText(QStringLiteral("Brackets"));
    Click("pdmNewFolderButton");
    Settle();
    EXPECT_EQ(workspace.findChild<QTreeWidget*>(QStringLiteral("pdmFolders"))->findItems(QStringLiteral("Brackets"), Qt::MatchRecursive).size(), 1);

    Next<QDialog>([](QDialog& info) { info.findChild<QPushButton*>(QStringLiteral("pdmStopServer"))->click(); });
    Click("pdmServerInfoButton");
    Settle();
    EXPECT_FALSE(Page().IsConnected());
}

} // namespace
