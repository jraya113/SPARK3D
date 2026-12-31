// The page of the vault on a phone, together with a real server on this computer.
#include "google_stand_in.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/services/pdm/drive_vault.hpp"
#include "spark3d/services/pdm/vault.hpp"
#include "spark3d/services/pdm/vault_client.hpp"
#include "spark3d/services/pdm/vault_server.hpp"
#include "spark3d/services/pdm/workspace.hpp"
#include "spark3d/ui/tablet/icon_provider.hpp"
#include "spark3d/ui/tablet/tablet_bridge.hpp"
#include "spark3d/ui/vault/vault_viewer.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QInputMethodEvent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWidget>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <memory>

// The page uses buttons of the tablet. Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void LoadTabletResources() { Q_INIT_RESOURCE(tablet_resources); }

namespace {

using namespace spark3d;
using namespace spark3d::services::pdm;
using ui::vault::VaultViewer;

std::filesystem::path ToPath(const QString& text) { return std::filesystem::path(text.toStdU16String()); }

class VaultViewerTest : public testing::Test {
protected:
    void SetUp() override {
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, folder.filePath(QStringLiteral("settings")));
        const auto place = ToPath(folder.filePath(QStringLiteral("vault")));
        Vault::Create(place, "Workshop", "Admin", "long password");
        thread.start();
        context.moveToThread(&thread);
        QMetaObject::invokeMethod(&context, [&]() {
            server = new VaultServer(place);
            server->Files().AddUser({"Admin", Role::Administrator}, {"Vera", Role::Viewer, true}, "password of Vera");
            server->Listen(0, false);
            address = {QStringLiteral("127.0.0.1"), server->Port(), server->CertificateFingerprint()};
        }, Qt::BlockingQueuedConnection);
        Fill();
        viewer = std::make_unique<VaultViewer>(folder.filePath(QStringLiteral("phone")));
    }

    void TearDown() override {
        page.reset();
        viewer.reset();
        QMetaObject::invokeMethod(&context, [&]() { delete server; }, Qt::BlockingQueuedConnection);
        thread.quit();
        thread.wait();
    }

    /// An assembly in a folder with its part beside it, and a text.
    void Fill() {
        const auto source = ToPath(folder.filePath(QStringLiteral("source")));
        std::filesystem::create_directories(source);
        document::DocumentSession part;
        document::FeatureNode block;
        block.name = "Block";
        block.type = document::FeatureType::Box;
        block.parameters = {{"dx", 10.0}, {"dy", 20.0}, {"dz", 30.0}};
        ASSERT_TRUE(part.AddFeature(block).ok);
        ASSERT_TRUE(document::SaveDocument(part.ExportState(), source / "Block.SPARK"));
        document::ComponentLibrary library;
        document::DocumentSession assembly;
        document::FeatureNode placed;
        placed.type = document::FeatureType::Component;
        placed.componentFile = document::ComponentFileName(source / "Block.SPARK");
        placed.component = library.Load(placed.componentFile);
        ASSERT_TRUE(assembly.AddFeature(placed).ok);
        ASSERT_TRUE(document::SaveDocument(assembly.ExportState(), source / "Machine.SPARKS"));
        QFile text(folder.filePath(QStringLiteral("source/Notes.txt")));
        ASSERT_TRUE(text.open(QIODevice::WriteOnly));
        text.write("Oil it.");
        text.close();
        VaultClient client(address);
        const auto about = client.Connect();
        client.SignIn("Admin", "long password");
        Workspace files(client, about, ToPath(folder.filePath(QStringLiteral("admin"))), "desk");
        client.AddFolder(0, "Machines");
        files.Add(files.PlanAdd({source / "Machine.SPARKS", source / "Notes.txt"}, "Machines"), "First", false);
    }

    void Wait() { ASSERT_TRUE(QTest::qWaitFor([this]() { return !viewer->Busy(); }, 20000)); }
    void Connect(const QString& password = QStringLiteral("password of Vera")) {
        viewer->connectTo(QStringLiteral("127.0.0.1:%1").arg(address.port), QStringLiteral("Vera"), password);
        Wait();
    }
    qint64 IdOf(const QString& name) const {
        for (const auto& entry : viewer->Entries()) {
            if (entry.toMap()[QStringLiteral("name")] == name) {
                return entry.toMap()[QStringLiteral("id")].toLongLong();
            }
        }
        return -1;
    }

    void ShowPage() {
        LoadTabletResources();
        page = std::make_unique<QQuickWidget>();
        page->resize(412, 760);
        ui::tablet::AddIconProvider(*page->engine());
        auto* bridge = new ui::tablet::TabletBridge(session, page.get());
        page->rootContext()->setContextProperty(QStringLiteral("tabletBridge"), bridge);
        page->rootContext()->setContextProperty(QStringLiteral("vault"), viewer.get());
        page->setResizeMode(QQuickWidget::SizeRootObjectToView);
        page->setSource(QUrl(QStringLiteral("qrc:/spark3d/ui/vault/qml/VaultPage.qml")));
        for (const auto& error : page->errors()) {
            ADD_FAILURE() << error.toString().toStdString();
        }
        ASSERT_NE(page->rootObject(), nullptr);
        page->show();
        ASSERT_TRUE(QTest::qWaitForWindowExposed(page.get()));
    }
    static QQuickItem* Find(QQuickItem* at, const QString& name) {
        if (!at) { // The page has errors, which are reported already.
            return nullptr;
        }
        if (at->objectName() == name && at->isVisible()) {
            return at;
        }
        for (auto* child : at->childItems()) {
            if (auto* found = Find(child, name)) {
                return found;
            }
        }
        return nullptr;
    }
    void Tap(const QString& name) {
        QQuickItem* item = nullptr;
        ASSERT_TRUE(QTest::qWaitFor([&]() { return (item = Find(page->rootObject(), name)) != nullptr; }, 5000)) << name.toStdString();
        QTest::qWait(30);
        QTest::mouseClick(page.get(), Qt::LeftButton, {}, item->mapToScene({item->width() / 2, item->height() / 2}).toPoint());
    }
    void Picture(const char* name) const {
        const QString place = qEnvironmentVariable("SPARK3D_TEST_PICTURES");
        if (!place.isEmpty()) {
            QTest::qWait(300);
            page->grab().save(place + QLatin1Char('/') + QString::fromLatin1(name) + QStringLiteral(".png"));
        }
    }

    QTemporaryDir folder;
    QThread thread;
    QObject context;
    VaultServer* server = nullptr;
    ServerAddress address;
    document::DocumentSession session;
    std::unique_ptr<VaultViewer> viewer;
    std::unique_ptr<QQuickWidget> page;
};

TEST_F(VaultViewerTest, AsksForTheFingerprintOnlyOnce) {
    Connect();
    EXPECT_EQ(viewer->Step(), QStringLiteral("fingerprint")) << viewer->Error().toStdString();
    EXPECT_EQ(viewer->Fingerprint(), address.fingerprint);
    EXPECT_FALSE(viewer->ChangedServer());
    viewer->trust();
    Wait();
    EXPECT_EQ(viewer->Step(), QStringLiteral("files")) << viewer->Error().toStdString();
    EXPECT_EQ(viewer->Title(), QStringLiteral("Workshop"));
    viewer->leave();
    EXPECT_EQ(viewer->Step(), QStringLiteral("signin"));
    EXPECT_TRUE(viewer->Entries().isEmpty());
    Connect();
    EXPECT_EQ(viewer->Step(), QStringLiteral("files")) << viewer->Error().toStdString();
}

TEST_F(VaultViewerTest, LeavingAndComingBackAtOnceWorks) {
    Connect();
    viewer->trust();
    Wait();
    for (int time = 0; time < 40; ++time) {
        viewer->refresh(); // Still under way when the user leaves
        QTest::qWait(time % 4);
        viewer->leave();
        QTest::qWait(time % 3);
        Connect();
        ASSERT_EQ(viewer->Step(), QStringLiteral("files")) << viewer->Error().toStdString();
    }
}

TEST_F(VaultViewerTest, SaysWhenTheSignInOrTheAddressIsWrong) {
    viewer->connectTo(QStringLiteral("not an address"), QStringLiteral("Vera"), {});
    EXPECT_FALSE(viewer->Error().isEmpty());
    Connect(QStringLiteral("something else"));
    viewer->trust();
    Wait();
    EXPECT_EQ(viewer->Step(), QStringLiteral("signin"));
    EXPECT_TRUE(viewer->Error().contains(QStringLiteral("password"))) << viewer->Error().toStdString();
}

TEST_F(VaultViewerTest, GetsAnAssemblyWithItsParts) {
    Connect();
    viewer->trust();
    Wait();
    ASSERT_EQ(viewer->Entries().size(), 1);
    viewer->openFolder(IdOf(QStringLiteral("Machines")));
    Wait();
    EXPECT_EQ(viewer->Place(), QStringLiteral("Machines"));
    EXPECT_EQ(viewer->Entries().size(), 3);
    for (const auto& entry : viewer->Entries()) {
        const auto file = entry.toMap();
        EXPECT_EQ(file[QStringLiteral("canOpen")].toBool(), file[QStringLiteral("name")] != QStringLiteral("Notes.txt"));
    }
    QSignalSpy ready(viewer.get(), &VaultViewer::FilesReady);
    for (int time = 0; time < 2; ++time) { // The second time, both files are here already.
        viewer->openFile(IdOf(QStringLiteral("Machine.SPARKS")));
        Wait();
        ASSERT_EQ(ready.size(), time + 1) << viewer->Error().toStdString();
        const auto files = ready.back().front().toStringList();
        ASSERT_EQ(files.size(), 2);
        EXPECT_TRUE(files[0].endsWith(QStringLiteral("Workshop/Machines/Machine.SPARKS"))) << files[0].toStdString();
        EXPECT_TRUE(files[1].endsWith(QStringLiteral("Block.SPARK"))) << files[1].toStdString();
        EXPECT_TRUE(QFileInfo::exists(files[0]) && QFileInfo::exists(files[1]));
    }
    VaultClient client(address);
    static_cast<void>(client.Connect());
    client.SignIn("Admin", "long password");
    EXPECT_TRUE(client.CheckedOutFiles().empty()); // Looking reserves nothing.
}

TEST_F(VaultViewerTest, LooksIntoAVaultInGoogleDrive) {
    test::GoogleStandIn google;
    qputenv("SPARK3D_GOOGLE_STAND_IN", google.Address().toLatin1());
    const GoogleClient known{"an id", "not a secret"};
    const auto drive = [&known]() { return std::make_unique<GoogleDrive>(known, "1//lasting+token", GoogleAddresses::Current()); };
    const auto made = DriveVault::Make(*drive(), "Garage");
    {
        VaultClient client(std::make_unique<DriveVault>(drive(), made, ToPath(folder.filePath(QStringLiteral("lists"))), "desk"));
        const auto about = client.Connect();
        client.SignIn("Ada", {});
        Workspace files(client, about, ToPath(folder.filePath(QStringLiteral("ada"))), "desk");
        files.Add(files.PlanAdd({ToPath(folder.filePath(QStringLiteral("source/Machine.SPARKS")))}, {}), "First", false);
    }
    const QString file = folder.filePath(QStringLiteral("client.json"));
    QFile client(file);
    ASSERT_TRUE(client.open(QIODevice::WriteOnly));
    client.write(R"({"installed": {"client_id": "an id", "client_secret": "not a secret"}})");
    client.close();
    QObject::connect(viewer.get(), &VaultViewer::ClientFileWanted, viewer.get(), [this, file]() { viewer->UseClientFile(file); });

    ShowPage();
    Tap(QStringLiteral("vaultInDrive"));
    EXPECT_TRUE(viewer->Drive());
    Tap(QStringLiteral("vaultConnectDrive"));
    EXPECT_FALSE(viewer->Error().isEmpty()); // The client file is missing.
    Tap(QStringLiteral("vaultClientFile"));
    EXPECT_TRUE(viewer->HasClient());
    Picture("phone-drive");
    Tap(QStringLiteral("vaultConnectDrive"));
    ASSERT_TRUE(QTest::qWaitFor([this]() { return viewer->Step() == QStringLiteral("code"); }, 10000)) << viewer->Error().toStdString();
    EXPECT_EQ(viewer->Code(), QStringLiteral("ABCD-EFGH"));
    Picture("phone-code");
    google.AnswerCode(true);
    ASSERT_TRUE(QTest::qWaitFor([this]() { return viewer->Step() == QStringLiteral("files") && !viewer->Busy(); }, 10000)) << viewer->Error().toStdString();
    EXPECT_EQ(viewer->Title(), QStringLiteral("Garage"));
    QSignalSpy ready(viewer.get(), &VaultViewer::FilesReady);
    viewer->openFile(IdOf(QStringLiteral("Machine.SPARKS")));
    Wait();
    ASSERT_EQ(ready.size(), 1) << viewer->Error().toStdString();
    EXPECT_EQ(ready.front().front().toStringList().size(), 2); // With its part
    const int entries = google.Count("spark3d", "entry");

    // With two vaults it asks which one. The sign-in lasts.
    static_cast<void>(DriveVault::Make(*drive(), "Attic"));
    viewer->leave();
    viewer->connectToDrive();
    Wait();
    EXPECT_EQ(viewer->Step(), QStringLiteral("vaults"));
    Picture("phone-vaults");
    Tap(QStringLiteral("vault 0"));
    ASSERT_TRUE(QTest::qWaitFor([this]() { return viewer->Step() == QStringLiteral("files") && !viewer->Busy(); }, 10000)) << viewer->Error().toStdString();
    EXPECT_EQ(viewer->Title(), QStringLiteral("Attic"));
    EXPECT_EQ(google.Count("spark3d", "entry"), entries + 1); // Looking changed nothing.

    // Nobody waits any more for a code after going back.
    Tap(QStringLiteral("vaultSignOut"));
    google.AnswerCode(false);
    viewer->connectToDrive();
    Wait();
    EXPECT_FALSE(viewer->Error().isEmpty());
    qunsetenv("SPARK3D_GOOGLE_STAND_IN");
}

TEST_F(VaultViewerTest, SearchesAndGoesBack) {
    Connect();
    viewer->trust();
    Wait();
    viewer->search(QStringLiteral("Block"));
    Wait();
    EXPECT_FALSE(viewer->AtTop());
    ASSERT_EQ(viewer->Entries().size(), 1);
    EXPECT_NE(IdOf(QStringLiteral("Block.SPARK")), -1);
    viewer->goUp();
    Wait();
    EXPECT_TRUE(viewer->AtTop());
    EXPECT_NE(IdOf(QStringLiteral("Machines")), -1);
}

TEST_F(VaultViewerTest, WorksByTouch) {
    ShowPage();
    const auto type = [this](const char* field, const QString& text) {
        auto* item = Find(page->rootObject(), QString::fromLatin1(field));
        ASSERT_NE(item, nullptr) << field;
        item->setProperty("text", text);
    };
    type("vaultServer", QStringLiteral("127.0.0.1:%1").arg(address.port));
    type("vaultUser", QStringLiteral("Vera"));
    type("vaultPassword", QStringLiteral("password of Vera"));
    Picture("vault-signin");
    Tap(QStringLiteral("vaultConnect"));
    ASSERT_TRUE(QTest::qWaitFor([this]() { return viewer->Step() == QLatin1String("fingerprint"); }, 20000)) << viewer->Error().toStdString();
    Picture("vault-fingerprint");
    Tap(QStringLiteral("vaultTrust"));
    ASSERT_TRUE(QTest::qWaitFor([this]() { return viewer->Entries().size() == 1; }, 20000)) << viewer->Error().toStdString();
    { // The program that checked the part in left a picture of it.
        VaultClient client(address);
        static_cast<void>(client.Connect());
        client.SignIn("Admin", "long password");
        QImage red(20, 20, QImage::Format_ARGB32);
        red.fill(Qt::red);
        QByteArray png;
        QBuffer buffer(&png);
        ASSERT_TRUE(buffer.open(QIODevice::WriteOnly) && red.save(&buffer, "PNG"));
        client.StorePictures({{client.FilesAt({"Machines/Block.SPARK"}).front().content, png.toBase64().toStdString()}});
    }
    Tap(QStringLiteral("entry Machines"));
    ASSERT_TRUE(QTest::qWaitFor([this]() { return viewer->Entries().size() == 3; }, 20000)) << viewer->Error().toStdString();
    const auto shows = [this](const char* entry) {
        auto* row = Find(page->rootObject(), QString::fromLatin1(entry));
        const auto* picture = row ? Find(row, QStringLiteral("picture")) : nullptr;
        return picture && picture->property("status").toInt() == 1; // Image.Ready
    };
    EXPECT_TRUE(QTest::qWaitFor([&]() { return shows("entry Block.SPARK"); }, 20000));
    EXPECT_FALSE(shows("entry Machine.SPARKS"));
    Picture("vault-files");
    QSignalSpy ready(viewer.get(), &VaultViewer::FilesReady);
    Tap(QStringLiteral("entry Notes.txt")); // Nothing on the phone can show it.
    Tap(QStringLiteral("entry Block.SPARK"));
    ASSERT_TRUE(QTest::qWaitFor([&]() { return !ready.empty(); }, 20000)) << viewer->Error().toStdString();
    EXPECT_EQ(ready.size(), 1);
    Tap(QStringLiteral("vaultBack"));
    EXPECT_TRUE(QTest::qWaitFor([this]() { return viewer->AtTop(); }, 5000));
    Wait();
    QSignalSpy closed(page->rootObject(), SIGNAL(closed()));
    Tap(QStringLiteral("vaultBack"));
    EXPECT_EQ(closed.size(), 1);
}

TEST_F(VaultViewerTest, SearchesWhileTheUserTypes) {
    Connect();
    viewer->trust();
    Wait();
    ShowPage();
    auto* box = Find(page->rootObject(), QStringLiteral("vaultSearch"));
    ASSERT_NE(box, nullptr);
    // Android's keyboard keeps the word that it is still putting together.
    QInputMethodEvent typed(QStringLiteral("Bloc"), {});
    box->forceActiveFocus();
    QCoreApplication::sendEvent(box, &typed);
    EXPECT_EQ(box->property("text").toString(), QString());
    ASSERT_TRUE(QTest::qWaitFor([this]() { return !viewer->AtTop() && !viewer->Busy(); }, 20000));
    EXPECT_NE(IdOf(QStringLiteral("Block.SPARK")), -1);
    EXPECT_TRUE(box->hasActiveFocus()) << "the user goes on";

    QInputMethodEvent gone;
    QCoreApplication::sendEvent(box, &gone);
    ASSERT_TRUE(QTest::qWaitFor([this]() { return viewer->AtTop() && !viewer->Busy(); }, 20000)) << "without a text, all files are back";
    EXPECT_NE(IdOf(QStringLiteral("Machines")), -1);
}

TEST_F(VaultViewerTest, TheSearchBoxIsEmptyAfterGoingBackAndAfterLeaving) {
    Connect();
    viewer->trust();
    Wait();
    ShowPage();
    const auto look = [this]() {
        auto* box = Find(page->rootObject(), QStringLiteral("vaultSearch"));
        ASSERT_NE(box, nullptr);
        box->setProperty("text", QStringLiteral("Block"));
        viewer->search(QStringLiteral("Block"));
        Wait();
        ASSERT_FALSE(viewer->AtTop());
    };
    const auto shown = [this]() {
        const auto* box = Find(page->rootObject(), QStringLiteral("vaultSearch"));
        return box ? box->property("text").toString().toStdString() : std::string("no search box");
    };
    look();
    Tap(QStringLiteral("vaultBack"));
    Wait();
    EXPECT_EQ(shown(), "");
    EXPECT_TRUE(viewer->AtTop());
    look();
    viewer->leave();
    Connect();
    EXPECT_EQ(shown(), "");
    EXPECT_NE(IdOf(QStringLiteral("Machines")), -1);
}

} // namespace

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    if (GTEST_FLAG_GET(list_tests)) {
        return RUN_ALL_TESTS();
    }
    QApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
