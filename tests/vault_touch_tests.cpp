// The app Spark Vault for tablets and phones, together with a real server on this computer.
#include "handed_file.hpp"
#include "pdm_touch_window.hpp"
#include "phone_vault.hpp"
#include "settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/services/pdm/vault.hpp"
#include "spark3d/services/pdm/vault_client.hpp"
#include "spark3d/services/pdm/vault_server.hpp"
#include "spark3d/services/pdm/workspace.hpp"
#include "touch_vault.hpp"

#include <gtest/gtest.h>

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QColor>
#include <QLabel>
#include <QPalette>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QToolButton>

#include <filesystem>
#include <memory>

namespace {

using namespace spark3d;
using namespace spark3d::ui::vault_app;
namespace pdm = spark3d::services::pdm;
namespace fs = std::filesystem;

/// A part, and an assembly that uses it.
void MakeModels(const fs::path& folder) {
    fs::create_directories(folder);
    document::DocumentSession part;
    document::FeatureNode block;
    block.name = "Block";
    block.type = document::FeatureType::Box;
    block.parameters = {{"dx", 10.0}, {"dy", 20.0}, {"dz", 30.0}};
    ASSERT_TRUE(part.AddFeature(block).ok);
    ASSERT_TRUE(document::SaveDocument(part.ExportState(), folder / "Block.SPARK"));
    document::ComponentLibrary library;
    document::DocumentSession assembly;
    document::FeatureNode placed;
    placed.type = document::FeatureType::Component;
    placed.componentFile = document::ComponentFileName(folder / "Block.SPARK");
    placed.component = library.Load(placed.componentFile);
    ASSERT_TRUE(assembly.AddFeature(placed).ok);
    ASSERT_TRUE(document::SaveDocument(assembly.ExportState(), folder / "Machine.SPARK"));
}

fs::path ToPath(const QString& text) { return fs::path(text.toStdU16String()); }

class HandedFileTest : public testing::Test {
protected:
    void SetUp() override { MakeModels(ToPath(In("vault"))); }
    QString In(const char* name) const { return folder.filePath(QString::fromLatin1(name)); }
    QTemporaryDir folder;
};

TEST_F(HandedFileTest, APartGoesAsItIs) {
    const QString part = In("vault/Block.SPARK");
    auto handed = HandOver(part, In("copies"));
    EXPECT_EQ(handed.file, part);
    EXPECT_TRUE(handed.canChange);
    EXPECT_TRUE(handed.note.isEmpty());
    EXPECT_FALSE(QFileInfo::exists(In("copies")));

    // A file that is not checked out is read-only in the folder of the vault.
    QFile::setPermissions(part, QFileDevice::ReadOwner);
    handed = HandOver(part, In("copies"));
    EXPECT_EQ(handed.canChange, QFileInfo(part).isWritable()); // An administrator may write anyway.
    QFile::setPermissions(part, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

TEST_F(HandedFileTest, AnAssemblyTakesItsPartsAlong) {
    const auto handed = HandOver(In("vault/Machine.SPARK"), In("copies"));
    ASSERT_EQ(handed.file, In("copies/Machine.SPARK")) << handed.problem.toStdString();
    EXPECT_FALSE(handed.canChange);
    EXPECT_FALSE(handed.note.isEmpty());
    fs::remove_all(ToPath(In("vault")));
    const auto documents = package::DocumentsIn(ToPath(handed.file));
    ASSERT_EQ(documents.size(), 2U);
    EXPECT_EQ(documents.back().name, "Block");

    // The next one takes its place.
    MakeModels(ToPath(In("vault")));
    fs::rename(ToPath(In("vault/Machine.SPARK")), ToPath(In("vault/Pump.SPARK")));
    EXPECT_EQ(HandOver(In("vault/Pump.SPARK"), In("copies")).file, In("copies/Pump.SPARK"));
    EXPECT_FALSE(QFileInfo::exists(handed.file));
}

TEST_F(HandedFileTest, OtherFilesGoAsTheyAre) {
    for (const auto* name : {"Broken.SPARK", "Pump.step", "Pump.winst"}) {
        QFile file(In("vault/") + QString::fromLatin1(name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write("no model");
        file.close();
        const auto handed = HandOver(file.fileName(), In("copies"));
        EXPECT_EQ(handed.file, file.fileName());
        EXPECT_TRUE(handed.problem.isEmpty());
    }
}

class VaultTouchTest : public testing::Test {
protected:
    void SetUp() override {
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, In("settings"));
        ui::desktop::Settings().clear();
        const auto place = ToPath(In("vault"));
        pdm::Vault::Create(place, "Workshop", "ada", "correct horse");
        thread.start();
        context.moveToThread(&thread);
        QMetaObject::invokeMethod(&context, [&]() {
            server = new pdm::VaultServer(place);
            server->Listen(0, false);
            address = {QStringLiteral("127.0.0.1"), server->Port(), server->CertificateFingerprint()};
        }, Qt::BlockingQueuedConnection);
        const auto source = ToPath(In("source"));
        MakeModels(source);
        pdm::VaultClient client(address);
        const auto about = client.Connect();
        client.SignIn("ada", "correct horse");
        pdm::Workspace files(client, about, ToPath(In("admin")), "desk");
        files.Add(files.PlanAdd({source / "Machine.SPARK"}, ""), "First", false);
    }
    void TearDown() override {
        QMetaObject::invokeMethod(&context, [&]() { delete server; }, Qt::BlockingQueuedConnection);
        thread.quit();
        thread.wait();
    }
    QString In(const char* name) const { return folder.filePath(QString::fromLatin1(name)); }

    static QQuickItem* Find(QQuickItem* at, const QString& name) {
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

    QTemporaryDir folder;
    QThread thread;
    QObject context;
    pdm::VaultServer* server = nullptr;
    pdm::ServerAddress address;
};

TEST_F(VaultTouchTest, APhoneHandsAnAssemblyOver) {
    QStringList opened;
    PhoneVault window(In("phone"), [&opened](const QString& file) { opened << file; });
    for (const auto& error : window.View()->errors()) {
        ADD_FAILURE() << error.toString().toStdString();
    }
    ASSERT_NE(window.View()->rootObject(), nullptr);
    window.show();
    auto& viewer = window.Viewer();
    const auto wait = [&viewer]() { ASSERT_TRUE(QTest::qWaitFor([&viewer]() { return !viewer.Busy(); }, 20000)); };
    viewer.connectTo(QStringLiteral("127.0.0.1:%1").arg(address.port), QStringLiteral("ada"), QStringLiteral("correct horse"));
    wait();
    viewer.trust();
    wait();
    ASSERT_EQ(viewer.Step(), QStringLiteral("files")) << viewer.Error().toStdString();
    QQuickItem* entry = nullptr;
    ASSERT_TRUE(QTest::qWaitFor([&]() { return (entry = Find(window.View()->rootObject(), QStringLiteral("entry Machine.SPARK"))) != nullptr; }, 5000));
    QTest::qWait(30);
    QTest::mouseClick(window.View(), Qt::LeftButton, {}, entry->mapToScene({entry->width() / 2, entry->height() / 2}).toPoint());
    ASSERT_TRUE(QTest::qWaitFor([&]() { return !opened.isEmpty(); }, 20000)) << viewer.Error().toStdString();
    EXPECT_EQ(opened.size(), 1);
    EXPECT_EQ(QFileInfo(opened.front()).fileName(), QStringLiteral("Machine.SPARK"));
    EXPECT_EQ(package::DocumentsIn(ToPath(HandOver(opened.front(), In("handed")).file)).size(), 2U);

    window.Say(QStringLiteral("SPARK3D is not on this device."));
    EXPECT_NE(Find(window.View()->rootObject(), QStringLiteral("vaultMessage")), nullptr);
    EXPECT_TRUE(window.GoBack()); // Closes the message.
    EXPECT_EQ(Find(window.View()->rootObject(), QStringLiteral("vaultMessage")), nullptr);
    EXPECT_FALSE(window.GoBack());
    const auto back = [&]() { return Find(window.View()->rootObject(), QStringLiteral("vaultBack")); };
    EXPECT_EQ(back(), nullptr) << "nothing comes before the first page";
    viewer.search(QStringLiteral("Machine"));
    wait();
    ASSERT_NE(back(), nullptr);
    QMetaObject::invokeMethod(back(), "clicked");
    wait();
    EXPECT_TRUE(viewer.AtTop());
}

TEST_F(VaultTouchTest, ATabletHasOnlyCommandsThatNeedNoOpenDocument) {
    TouchVault vault([](const QString&) {});
    auto& window = vault.Window();
    EXPECT_TRUE(window.isVisible());
    EXPECT_TRUE(vault.Page().isVisible());
    for (const auto* name : {"pdmTouchAdd", "pdmTouchClose"}) {
        EXPECT_EQ(window.findChild<QToolButton*>(QString::fromLatin1(name)), nullptr) << name;
    }
    for (const auto* name : {"pdmPlaceButton", "pdmShareViewButton"}) {
        EXPECT_EQ(window.findChild<QAction*>(QString::fromLatin1(name)), nullptr) << name;
    }
    EXPECT_NE(window.findChild<QToolButton*>(QStringLiteral("pdmTouchCheckOut")), nullptr);
    window.Say(QStringLiteral("SPARK3D is not on this device."), true);
    EXPECT_FALSE(window.findChild<QLabel*>(QStringLiteral("pdmTouchMessage"))->isHidden());
}

TEST_F(VaultTouchTest, APhoneCanBeDark) {
    {
        PhoneVault window(In("phone"), [](const QString&) {});
        window.show();
        auto* root = window.View()->rootObject();
        ASSERT_NE(root, nullptr);
        const auto behind = [&window]() { return window.palette().color(QPalette::Window); };
        EXPECT_GT(behind().lightness(), 200);
        auto* button = Find(root, QStringLiteral("vaultDarkButton"));
        ASSERT_NE(button, nullptr);
        QMetaObject::invokeMethod(button, "clicked");
        EXPECT_LT(behind().lightness(), 60);
        auto* page = Find(root, QStringLiteral("vaultPage"));
        ASSERT_NE(page, nullptr);
        EXPECT_EQ(page->property("color").value<QColor>(), behind());
        auto* title = Find(root, QStringLiteral("vaultTitle"));
        ASSERT_NE(title, nullptr);
        EXPECT_GT(title->property("color").value<QColor>().lightness(), 200);
    }
    PhoneVault next(In("phone"), [](const QString&) {}); // The next start
    EXPECT_LT(next.palette().color(QPalette::Window).lightness(), 60);
}

TEST_F(VaultTouchTest, ATabletCanBeDark) {
    const auto behind = []() { return QApplication::palette().color(QPalette::Window).lightness(); };
    {
        TouchVault vault([](const QString&) {});
        EXPECT_GT(behind(), 200);
        auto* dark = vault.Window().findChild<QAction*>(QStringLiteral("vaultDarkButton"));
        ASSERT_NE(dark, nullptr);
        EXPECT_FALSE(dark->isChecked());
        dark->trigger();
        EXPECT_LT(behind(), 90);
    }
    {
        TouchVault next([](const QString&) {}); // The next start
        EXPECT_LT(behind(), 90);
        next.Window().findChild<QAction*>(QStringLiteral("vaultDarkButton"))->trigger();
    }
    EXPECT_GT(behind(), 200);
}

} // namespace

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    if (GTEST_FLAG_GET(list_tests)) {
        return RUN_ALL_TESTS();
    }
    qputenv("QT_QPA_PLATFORM", "offscreen");
#if defined(Q_OS_WIN)
    // Without this folder the offscreen platform has no fonts there.
    if (!qEnvironmentVariableIsSet("QT_QPA_FONTDIR")) {
        qputenv("QT_QPA_FONTDIR", qgetenv("WINDIR") + "/Fonts");
    }
#endif
    // The page is not a 3D view, so it needs no graphics card.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    QApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
