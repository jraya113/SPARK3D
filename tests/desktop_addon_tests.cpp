// Add-ons with a library of their own: commands, undo steps, panels, questions and trust. The add-on is addon_example.cpp.
#include "desktop_test_fixture.hpp"
#include "addon_host.hpp"
#include "plugin_controller.hpp"
#include "settings.hpp"

#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QListWidget>
#include <QTableWidget>

namespace {

using spark3d::ui::desktop::AddonHost;
using spark3d::ui::desktop::PluginController;

class DesktopAddonTest : public DesktopWorkspaceTest {
protected:
    DesktopAddonTest() {
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Plugins().Refresh();
    }
    PluginController& Plugins() { return *workspace.findChild<PluginController*>(QStringLiteral("pluginController")); }
    AddonHost& Host() { return *Plugins().findChild<AddonHost*>(); }

    /// Adds the example with these commands, written as JSON.
    void AddExample(const QString& commands, const QString& qt = QStringLiteral(R"("qt": "6.0",)")) {
        const QDir folder(source.path());
        const QString library = QStringLiteral(SPARK3D_EXAMPLE_ADDON);
        const QString name = QFileInfo(library).fileName();
        QFile::copy(library, folder.filePath(name));
        QFile manifest(folder.filePath(QStringLiteral("addon.json")));
        ASSERT_TRUE(manifest.open(QIODevice::WriteOnly));
        manifest.write(QStringLiteral(R"({"api": 2, "id": "example", "name": "Example", "version": "1", "author": "Somebody", %1
            "library": {"%2": "%3"}, "commands": %4})")
                           .arg(qt, name.endsWith(QLatin1String(".dll")) ? QStringLiteral("windows") : QStringLiteral("linux"), name, commands)
                           .toUtf8());
        manifest.close();
        const auto opened = spark3d::services::plugins::OpenPlugin(std::filesystem::path(source.path().toStdU16String()));
        ASSERT_TRUE(opened) << opened.error;
        const auto added = Plugins().Add(opened.value);
        ASSERT_TRUE(added) << added.error;
        ASSERT_FALSE(Plugins().IsOn("example"));
    }
    void UseExample(const QString& commands) {
        AddExample(commands);
        Plugins().SetOn("example", true);
    }
    static QString Id(const char* command) { return QStringLiteral("plugin.example.") + QLatin1String(command); }

    QTemporaryDir settings;
    QTemporaryDir source;
};

const QString kPlain = QStringLiteral(R"([{"id": "boxes", "title": "Boxes"}, {"id": "half", "title": "Half"}, {"id": "other", "title": "Other"},
    {"id": "panel", "title": "Panel", "where": "anywhere", "group": "Windows"}, {"id": "parts", "title": "Parts", "where": "assembly"}])");

} // namespace

TEST_F(DesktopAddonTest, WhatACommandDoesIsOneUndoStep) {
    UseExample(kPlain);
    EXPECT_FALSE(Host().IsRunning("example")) << "it starts with its first command";
    Click(Id("boxes"));
    EXPECT_TRUE(Host().IsRunning("example")) << Error();
    EXPECT_EQ(session.ListBodies().size(), 2u) << Error();
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_FALSE(session.CanUndo());
}

TEST_F(DesktopAddonTest, ACommandThatFailsChangesNothing) {
    UseExample(kPlain);
    Click(Id("half"));
    EXPECT_NE(Error().find("half way"), std::string::npos) << Error();
    EXPECT_EQ(Error().find('<'), std::string::npos) << "the text of an add-on is no HTML";
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_FALSE(session.CanUndo());
    Click(Id("other"));
    EXPECT_NE(Error().find("unknown reason"), std::string::npos) << Error();
    Click(Id("parts"));
    EXPECT_NE(Error().find("assembl"), std::string::npos) << Error();
}

TEST_F(DesktopAddonTest, FieldsAreAskedBeforeTheCommandRuns) {
    UseExample(QStringLiteral(R"([{"id": "echo", "title": "Echo", "fields": [{"name": "size", "label": "Size", "kind": "number", "value": 3}]}])"));
    ClickAndAccept(Id("echo"), {{"answer_size", 5}});
    EXPECT_NE(Error().find(R"("size":5)"), std::string::npos) << Error();
}

TEST_F(DesktopAddonTest, HearsOfChangesAndStops) {
    UseExample(kPlain);
    Click(Id("boxes"));
    EXPECT_TRUE(QTest::qWaitFor([&]() { return status.find("Example changed document") != std::string::npos; }, 5000)) << status;
    Plugins().SetOn("example", false);
    EXPECT_FALSE(Host().IsRunning("example"));
    EXPECT_NE(status.find("Example stopped"), std::string::npos) << status;
    Plugins().SetOn("example", true);
    Click(Id("boxes"));
    EXPECT_EQ(session.ListBodies().size(), 4u) << "it can start again";
}

TEST_F(DesktopAddonTest, PanelsGoBeforeTheAddon) {
    UseExample(kPlain);
    Click(Id("panel"));
    EXPECT_TRUE(Error().empty()) << Error();
    QPointer<QDockWidget> dock = workspace.findChild<QDockWidget*>(QStringLiteral("addon.example.main"));
    ASSERT_NE(dock, nullptr);
    EXPECT_EQ(dock->windowTitle(), QStringLiteral("Example Panel"));
    QPointer<QWidget> content = dock->widget();
    ASSERT_NE(content, nullptr);
    dock->hide();
    Click(Id("panel"));
    EXPECT_FALSE(dock->isHidden());
    Plugins().SetOn("example", false);
    EXPECT_TRUE(dock.isNull());
    EXPECT_TRUE(content.isNull());
}

TEST_F(DesktopAddonTest, OnlyAPersonWhoTrustsItSwitchesItOn) {
    AddExample(kPlain);
    const auto check = [&](const char* answer) {
        QTimer::singleShot(0, [&, answer]() {
            auto* window = QApplication::activeModalWidget();
            ASSERT_NE(window, nullptr);
            QTimer::singleShot(0, [answer]() {
                auto* question = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                ASSERT_NE(question, nullptr);
                EXPECT_TRUE(question->informativeText().contains(QStringLiteral("Somebody")));
                EXPECT_EQ(question->defaultButton(), question->button(QMessageBox::Cancel));
                answer ? question->findChild<QPushButton*>(QString::fromLatin1(answer))->click() : question->reject();
            });
            auto* item = window->findChild<QListWidget*>(QStringLiteral("pluginList"))->item(0);
            item->setCheckState(Qt::Checked);
            EXPECT_EQ(item->checkState() == Qt::Checked, answer != nullptr);
            window->findChild<QPushButton*>(QStringLiteral("closePlugins"))->click();
        });
        Click(QStringLiteral("addonsButton"));
    };
    check(nullptr);
    EXPECT_FALSE(Plugins().IsOn("example"));
    check("useAddon");
    EXPECT_TRUE(Plugins().IsOn("example"));
    EXPECT_FALSE(Plugins().ScriptOf("example", "boxes")) << "AI programs must not run it";
}

TEST_F(DesktopAddonTest, AYesToScriptsIsNoYesToALibrary) {
    UseExample(kPlain);
    QFile manifest(PluginController::Folder() + QStringLiteral("/example/addon.json"));
    ASSERT_TRUE(manifest.open(QIODevice::ReadOnly));
    const QByteArray library = manifest.readAll();
    manifest.close();
    const auto write = [&](const char* name, const QByteArray& content) {
        QFile file(PluginController::Folder() + QStringLiteral("/example/") + QString::fromLatin1(name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(content);
    };
    write("do.js", "print(1);");
    write("addon.json", R"({"api": 1, "id": "example", "name": "E", "version": "1", "commands": [{"id": "do", "title": "Do", "script": "do.js"}]})");
    Plugins().Refresh();
    EXPECT_FALSE(Plugins().IsOn("example"));
    Plugins().SetOn("example", true);
    EXPECT_TRUE(Plugins().IsOn("example"));
    write("addon.json", library);
    Plugins().Refresh();
    EXPECT_FALSE(Plugins().IsOn("example"));
}

TEST_F(DesktopAddonTest, QtHasToFit) {
    EXPECT_TRUE(AddonHost::WhyNotWithQt("").isEmpty());
    EXPECT_TRUE(AddonHost::WhyNotWithQt(qVersion()).isEmpty());
    EXPECT_TRUE(AddonHost::WhyNotWithQt("6.0").isEmpty());
    EXPECT_FALSE(AddonHost::WhyNotWithQt("5.15").isEmpty());
    EXPECT_FALSE(AddonHost::WhyNotWithQt("6.99").isEmpty());
    AddExample(kPlain, QString());
    Plugins().SetOn("example", true);
    Click(Id("panel"));
    EXPECT_NE(Error().find("\"qt\""), std::string::npos) << Error();
}

/// Each function of SPARK3D that can answer without a window, called by a command that has its name as the only choice.
TEST_F(DesktopAddonTest, FunctionsAnswerOrSayWhyNot) {
    UseExample(QStringLiteral(R"([{"id": "call", "title": "Call", "where": "anywhere", "fields": [
        {"name": "function", "label": "Function", "kind": "text"}, {"name": "arguments", "label": "Arguments", "kind": "text"}]}])"));
    AddBox(10, 10, 10);
    const auto call = [&](const QString& function, const QString& arguments = {}) {
        ClickAndUse(Id("call"), [&](QDialog& panel) {
            panel.findChild<QLineEdit*>(QStringLiteral("answer_function"))->setText(function);
            panel.findChild<QLineEdit*>(QStringLiteral("answer_arguments"))->setText(arguments);
            panel.accept();
        });
        return Error();
    };
    EXPECT_NE(call(QStringLiteral("document.info")).find(R"("kind":"part")"), std::string::npos) << Error();
    EXPECT_NE(call(QStringLiteral("document.selection")).find("selected"), std::string::npos) << Error();
    EXPECT_NE(call(QStringLiteral("model.list_bodies")).find("volume"), std::string::npos) << Error();
    EXPECT_NE(call(QStringLiteral("none.such")).find("no function"), std::string::npos) << Error();
    EXPECT_NE(call(QStringLiteral("edit.begin")).find("one undo step already"), std::string::npos) << Error();
    EXPECT_NE(call(QStringLiteral("edit.end")).find("no edit"), std::string::npos) << Error();
    EXPECT_NE(call(QStringLiteral("document.export"), QStringLiteral("file:box.step")).find("whole path"), std::string::npos) << Error();
#ifdef SPARK3D_HAS_PRESENTATION
    const QString file = QDir(source.path()).filePath(QStringLiteral("box.step"));
    EXPECT_NE(call(QStringLiteral("document.export"), QStringLiteral("file:") + file).find("leftOut"), std::string::npos) << Error();
    ASSERT_TRUE(QFile::exists(file));
    EXPECT_NE(call(QStringLiteral("document.import"), QStringLiteral("file:") + file).find("bodies"), std::string::npos) << Error();
#endif
    EXPECT_EQ(session.ListBodies().size(), 1u) << "the command says its answer as an error, so nothing stays";
}

TEST_F(DesktopAddonTest, TheSampleOfTheKitWorks) {
    QFile text(QStringLiteral(SPARK3D_ADDON_KIT "/samples/body-table/addon.json.in"));
    ASSERT_TRUE(text.open(QIODevice::ReadOnly));
    QFile manifest(QDir(source.path()).filePath(QStringLiteral("addon.json")));
    ASSERT_TRUE(manifest.open(QIODevice::WriteOnly));
    manifest.write(text.readAll().replace("@Qt6_VERSION@", qVersion()));
    manifest.close();
    for (const char* name : {"body_table.dll", "body_table.so"}) { // One of them is not for this computer.
        ASSERT_TRUE(QFile::copy(QStringLiteral(SPARK3D_SAMPLE_ADDON), QDir(source.path()).filePath(QString::fromLatin1(name))));
    }
    const auto opened = spark3d::services::plugins::OpenPlugin(std::filesystem::path(source.path().toStdU16String()));
    ASSERT_TRUE(opened) << opened.error;
    ASSERT_TRUE(Plugins().Add(opened.value));
    Plugins().SetOn("body-table", true);

    Click(QStringLiteral("plugin.body-table.show"));
    const auto* table = workspace.findChild<QTableWidget*>();
    ASSERT_NE(table, nullptr) << Error();
    EXPECT_EQ(table->rowCount(), 0);
    AddBox(20, 30, 40, {5, 0, 0});
    emit workspace.DocumentMutated();
    ASSERT_TRUE(QTest::qWaitFor([&]() { return table->rowCount() == 1; }, 5000));
    EXPECT_EQ(table->item(0, 1)->text(), QStringLiteral("24.00"));
    EXPECT_EQ(table->item(0, 4)->text(), QStringLiteral("40.0"));

    ClickAndAccept(QStringLiteral("plugin.body-table.block"), {{"answer_room", 5}});
    ASSERT_EQ(session.ListBodies().size(), 2u) << Error();
    const auto& bounds = session.ListBodies().back().bounds;
    EXPECT_NEAR(bounds.min.x, 0.0, 1e-3);
    EXPECT_NEAR(bounds.SizeZ(), 50.0, 1e-3);
}
