// The app Spark Vault for tablets and phones, together with a real server on this computer.
#include "handed_file.hpp"
#include "pdm_touch_window.hpp"
#include "phone_vault.hpp"
#include "settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/safe_file.hpp"
#include "spark3d/package/writer.hpp"
#include "spark3d/services/pdm/vault.hpp"
#include "spark3d/services/pdm/vault_client.hpp"
#include "spark3d/services/pdm/vault_server.hpp"
#include "spark3d/services/pdm/workspace.hpp"
#include "touch_vault.hpp"
#include "vault_window.hpp"

#include <gtest/gtest.h>

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QColor>
#include <QCryptographicHash>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPalette>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QSettings>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QThread>
#include <QToolButton>

#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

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

    window.Say(QStringLiteral("Spark Designer is not on this device."));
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
    window.Say(QStringLiteral("Spark Designer is not on this device."), true);
    EXPECT_FALSE(window.findChild<QLabel*>(QStringLiteral("pdmTouchMessage"))->isHidden());
}

QWidget* OpenWindow(const char* name) {
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (widget->isVisible() && widget->objectName() == QLatin1String(name)) {
            return widget;
        }
    }
    return nullptr;
}

TEST_F(VaultTouchTest, ATabletHasTheManualAndAbout) {
    TouchVault vault([](const QString&) {});
    for (const auto& [button, name] : {std::pair{"vaultManualButton", "manualWindow"}, std::pair{"vaultAboutButton", "aboutWindow"}}) {
        auto* action = vault.Window().findChild<QAction*>(QString::fromLatin1(button));
        ASSERT_NE(action, nullptr) << button;
        action->trigger();
        auto* open = OpenWindow(name);
        ASSERT_NE(open, nullptr) << name;
        EXPECT_TRUE(open->windowTitle().contains(QStringLiteral("Spark Vault")));
        open->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
}

TEST_F(VaultTouchTest, APhoneHasTheManualAndAbout) {
    PhoneVault window(In("phone"), [](const QString&) {});
    window.show();
    auto* root = window.View()->rootObject();
    ASSERT_NE(root, nullptr);
    auto* choices = root->findChild<QQuickItem*>(QStringLiteral("vaultHelp"));
    ASSERT_NE(choices, nullptr);
    for (const auto& [button, name] : {std::pair{"vaultManualButton", "manualWindow"}, std::pair{"vaultAboutButton", "aboutWindow"}}) {
        EXPECT_FALSE(choices->isVisible());
        QMetaObject::invokeMethod(Find(root, QStringLiteral("vaultHelpButton")), "clicked");
        EXPECT_TRUE(choices->isVisible());
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            QTest::qWait(200);
            window.grab().save(pictures + QStringLiteral("/vault-phone-help.png"));
        }
        QMetaObject::invokeMethod(Find(root, QString::fromLatin1(button)), "clicked");
        EXPECT_FALSE(choices->isVisible());
        auto* open = OpenWindow(name);
        ASSERT_NE(open, nullptr) << name;
        EXPECT_TRUE(open->windowTitle().contains(QStringLiteral("Spark Vault")));
        open->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    QMetaObject::invokeMethod(Find(root, QStringLiteral("vaultHelpButton")), "clicked");
    EXPECT_TRUE(window.GoBack()); // Closes only the choices.
    EXPECT_FALSE(choices->isVisible());
}

/// A pump with its motor, and work instructions for it, stored as from another computer. They are in the pictures of the manual.
class VaultInstructionsTest : public VaultTouchTest {
protected:
    static document::FeatureNode Round(double x, double y, double z, std::array<double, 3> direction, double radius, double height) {
        document::FeatureNode node;
        node.type = document::FeatureType::Cylinder;
        node.origin = {x, y, z};
        node.direction = {direction[0], direction[1], direction[2]};
        node.parameters = {{"radius", radius}, {"height", height}};
        return node;
    }
    static document::FeatureNode Block(double x, double y, double z, double dx, double dy, double dz) {
        document::FeatureNode node;
        node.type = document::FeatureType::Box;
        node.origin = {x, y, z};
        node.parameters = {{"dx", dx}, {"dy", dy}, {"dz", dz}};
        return node;
    }
    static void Save(const fs::path& file, const std::vector<document::FeatureNode>& features) {
        document::DocumentSession session;
        for (const auto& feature : features) {
            ASSERT_TRUE(session.AddFeature(feature).ok);
        }
        ASSERT_TRUE(document::SaveDocument(session.ExportState(), file));
    }
    static void SavePump(const fs::path& folder, bool hasCap) {
        document::ComponentLibrary library;
        std::vector<document::FeatureNode> parts;
        for (const char* name : {"Base.SPARK", "Housing.SPARK", "Motor.SPARK", "Cap.SPARK"}) {
            document::FeatureNode placed;
            placed.type = document::FeatureType::Component;
            placed.componentFile = document::ComponentFileName(folder / name);
            placed.component = library.Load(placed.componentFile);
            if (hasCap || std::string_view(name) != "Cap.SPARK") {
                parts.push_back(std::move(placed));
            }
        }
        Save(folder / "Pump.SPARK", parts);
    }
    static void SaveInstruction(const fs::path& file, const std::string& model) {
        QFile bytes(QString::fromStdU16String((file.parent_path() / model).u16string()));
        ASSERT_TRUE(bytes.open(QIODevice::ReadOnly));
        const std::string sha = QCryptographicHash::hash(bytes.readAll(), QCryptographicHash::Sha256).toHex().toStdString();
        const std::string project = R"({"model":{"source":{"path":")" + model + R"(","sha256":")" + sha + R"("}}})";
        package::Writer writer;
        ASSERT_TRUE(writer.Add(package::Pack({"project.json", project, 0}).value()));
        ASSERT_EQ(package::WriteSafely(file, std::move(writer).Finish()), "");
    }
    void StorePump() {
        const auto source = ToPath(In("pump"));
        fs::create_directories(source);
        Save(source / "Base.SPARK", {Block(-60, -35, 0, 200, 70, 10), Block(60, -20, 10, 70, 40, 18)});
        Save(source / "Housing.SPARK", {Round(0, -28, 48, {0, 1, 0}, 38, 40), Round(24, -8, 70, {0, 0, 1}, 9, 45), Round(24, -8, 112, {0, 0, 1}, 16, 6)});
        Save(source / "Motor.SPARK", {Round(50, 0, 50, {1, 0, 0}, 24, 90), Round(140, 0, 50, {1, 0, 0}, 26, 8), Round(30, 0, 50, {1, 0, 0}, 7, 20)});
        Save(source / "Cap.SPARK", {Round(0, -36, 48, {0, 1, 0}, 30, 8), Round(0, -52, 48, {0, 1, 0}, 12, 16)});
        SavePump(source, false);
        pdm::VaultClient client(address);
        const auto about = client.Connect();
        client.SignIn("ada", "correct horse");
        const auto root = ToPath(In("office"));
        pdm::Workspace files(client, about, root, "desk");
        SaveInstruction(source / "Assemble the pump.winst", "Pump.SPARK");
        files.Add(files.PlanAdd({source / "Assemble the pump.winst"}, ""), "First draft", false);
        const auto pump = client.FilesAt({"Pump.SPARK"}).at(0).id;
        files.CheckOut({pump});
        Save(files.Root() / "Cap.SPARK", {Round(0, -36, 48, {0, 1, 0}, 30, 8), Round(0, -52, 48, {0, 1, 0}, 12, 16)});
        SavePump(files.Root(), true);
        std::ignore = files.CheckIn({pump}, "Has a cap now", false);
        fs::copy_file(files.Root() / "Pump.SPARK", source / "Pump.SPARK", fs::copy_options::overwrite_existing);
        SaveInstruction(files.Root() / "Change the seal.winst", "Pump.SPARK");
        files.Add(files.PlanAdd({files.Root() / "Change the seal.winst"}, ""), "For the service team", false);
    }
    /// Answers the dialog with this name once it is open.
    static void Next(QObject& window, const char* name, std::function<void(QDialog&)> use, int tries = 1000) {
        QTimer::singleShot(10, &window, [&window, name, use = std::move(use), tries]() {
            auto* open = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (open && open->objectName() == QLatin1String(name)) {
                use(*open);
            } else if (tries > 0) {
                Next(window, name, use, tries - 1);
            } else {
                ADD_FAILURE() << name << " did not open";
            }
        });
    }
    void Connect(VaultWindow& window) {
        Next(window, "pdmConnectDialog", [&](QDialog& dialog) {
            const auto type = [&dialog](const char* field, const QString& text) { dialog.findChild<QLineEdit*>(QLatin1String(field))->setText(text); };
            type("pdmServer", QStringLiteral("127.0.0.1:%1").arg(address.port));
            type("pdmUser", QStringLiteral("ada"));
            type("pdmPassword", QStringLiteral("correct horse"));
            type("pdmFolder", In("copies"));
            Next(window, "pdmFingerprint", [](QDialog& box) { dynamic_cast<QMessageBox&>(box).button(QMessageBox::Yes)->click(); });
            dialog.accept();
        });
        window.findChild<QToolButton*>(QStringLiteral("pdmConnectButton"))->click();
        ASSERT_TRUE(QTest::qWaitFor([&]() { return window.Page().IsConnected() && window.Page().IsIdle(); }, 20000));
    }
};

TEST_F(VaultInstructionsTest, AnInstructionOpensFromItsAssembly) {
    StorePump();
    std::vector<std::pair<QString, QString>> started;
    VaultWindow window([&](const QString& program, const QString& file) {
        started.emplace_back(program, file);
        return true;
    });
#ifdef Q_OS_WIN
    const QString instructor = In("InstructorAuthor.exe"); // Windows takes no other file for a program.
#else
    const QString instructor = In("InstructorAuthor");
#endif
    QFile program(instructor);
    ASSERT_TRUE(program.open(QIODevice::WriteOnly));
    program.close();
    program.setPermissions(program.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
    RememberProgram(Program::Instructor, instructor);
    window.resize(1500, 860);
    window.show();
    Connect(window);
    const auto settle = [&]() { ASSERT_TRUE(QTest::qWaitFor([&]() { return window.Page().IsIdle(); }, 20000)); };
    auto* list = window.findChild<QTableWidget*>(QStringLiteral("pdmTable"));
    const auto found = list->findItems(QStringLiteral("Pump.SPARK"), Qt::MatchExactly);
    ASSERT_FALSE(found.isEmpty());
    list->selectRow(found.front()->row());
    settle();
    auto* table = window.findChild<QTableWidget*>(QStringLiteral("pdmInstructions"));
    ASSERT_NE(table, nullptr);
    ASSERT_TRUE(QTest::qWaitFor([&]() { return table->rowCount() == 2; }, 20000));
    const auto rowOf = [&](const char* name) { return table->findItems(QString::fromLatin1(name), Qt::MatchExactly).front()->row(); };
    EXPECT_EQ(table->item(rowOf("Assemble the pump.winst"), 1)->text(), QStringLiteral("1, the latest is 2"));
    EXPECT_EQ(table->item(rowOf("Change the seal.winst"), 1)->text(), QStringLiteral("2"));
    if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
        QTest::qWait(4000); // For the small pictures and the preview
        auto* details = window.findChild<QTabWidget*>(QStringLiteral("pdmDetails"));
        details->setCurrentIndex(1); // Versions. The first tab shows the test's folder.
        QTest::qWait(100);
        window.grab().save(pictures + QStringLiteral("/vault-window.png"));
        details->setCurrentWidget(table);
        QTest::qWait(100);
        window.Page().grab().save(pictures + QStringLiteral("/vault-instructions.png"));
    }
    emit table->cellDoubleClicked(rowOf("Change the seal.winst"), 0);
    settle();
    ASSERT_EQ(started.size(), 1U);
    EXPECT_EQ(started.front().first, instructor);
    EXPECT_TRUE(started.front().second.endsWith(QStringLiteral("Change the seal.winst"))) << started.front().second.toStdString();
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
