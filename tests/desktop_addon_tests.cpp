// Add-ons with a program of their own: commands, undo steps, panels, questions and trust. The add-on is addon_example.cpp.
#include "desktop_test_fixture.hpp"
#include "addon_host.hpp"
#include "plugin_controller.hpp"
#include "settings.hpp"

#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QListWidget>
#include <QProgressDialog>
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
    void AddExample(const QString& commands) {
        const QDir files(source.path());
        const QString program = QStringLiteral(SPARK3D_EXAMPLE_ADDON);
        const QString name = QFileInfo(program).fileName();
        QFile::copy(program, files.filePath(name));
        QFile manifest(files.filePath(QStringLiteral("addon.json")));
        ASSERT_TRUE(manifest.open(QIODevice::WriteOnly));
        manifest.write(QStringLiteral(R"({"api": 2, "id": "example", "name": "Example", "version": "1", "author": "Somebody",
            "program": {"%1": "%2"}, "commands": %3})")
                           .arg(name.endsWith(QLatin1String(".exe")) ? QStringLiteral("windows") : QStringLiteral("linux"), name, commands)
                           .toUtf8());
        manifest.close();
        AddFolder();
        ASSERT_FALSE(Plugins().IsOn("example"));
    }
    /// Adds what is in the folder `source`.
    void AddFolder() {
        const auto opened = spark3d::services::plugins::OpenPlugin(std::filesystem::path(source.path().toStdU16String()));
        ASSERT_TRUE(opened) << opened.error;
        const auto added = Plugins().Add(opened.value);
        ASSERT_TRUE(added) << added.error;
    }
    void UseFolder(const char* id) {
        AddFolder();
        Plugins().SetOn(id, true);
    }
    void UseExample(const QString& commands) {
        AddExample(commands);
        Plugins().SetOn("example", true);
    }
    static QString Id(const char* command) { return QStringLiteral("plugin.example.") + QLatin1String(command); }

    QTemporaryDir settings;
    QTemporaryDir source;
};

const QString kPlain = QStringLiteral(R"([{"id": "boxes", "title": "Boxes"}, {"id": "half", "title": "Half"}, {"id": "crash", "title": "Crash"},
    {"id": "leave", "title": "Leave"}, {"id": "hang", "title": "Hang"}, {"id": "noise", "title": "Noise"}, {"id": "stay", "title": "Stay"},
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
    Plugins().SetOn("example", true);
    Click(Id("boxes"));
    EXPECT_EQ(session.ListBodies().size(), 4u) << "it can start again";
}

TEST_F(DesktopAddonTest, AFaultInItStopsOnlyTheAddon) {
    UseExample(kPlain);
    AddBox(10, 10, 10);
    Click(Id("panel"));
    QPointer<QDockWidget> dock = workspace.findChild<QDockWidget*>(QStringLiteral("addon.example.main"));
    ASSERT_NE(dock, nullptr) << Error();
    Click(Id("crash"));
    EXPECT_NE(Error().find("It went wrong"), std::string::npos) << Error();
    EXPECT_EQ(Error().find("First line"), std::string::npos) << Error();
    EXPECT_FALSE(Host().IsRunning("example"));
    EXPECT_EQ(session.ListBodies().size(), 1u);
    EXPECT_TRUE(QTest::qWaitFor([&]() { return dock.isNull(); }, 5000));

    Click(Id("boxes"));
    EXPECT_EQ(session.ListBodies().size(), 3u) << "it can start again. " << Error();
    Click(Id("leave"));
    EXPECT_NE(Error().find("before it was done"), std::string::npos) << Error();
}

TEST_F(DesktopAddonTest, TheMessageOfAFaultGoesWhenItRunsAgain) {
    UseExample(kPlain);
    Click(Id("crash"));
    ASSERT_NE(status.find("It went wrong"), std::string::npos) << status;
    Click(Id("panel")); // Changes nothing, so SPARK3D has nothing to say about it.
    EXPECT_TRUE(Host().IsRunning("example")) << Error();
    EXPECT_EQ(status.find("It went wrong"), std::string::npos) << status;
    EXPECT_TRUE(Error().empty()) << Error();

    auto* tell = workspace.findChild<QPushButton*>(QStringLiteral("panel_tell"));
    ASSERT_NE(tell, nullptr);
    tell->click();
    ASSERT_NE(status.find("main tell"), std::string::npos) << status;
    workspace.findChild<QPushButton*>(QStringLiteral("panel_quiet"))->click();
    EXPECT_EQ(status.find("main tell"), std::string::npos) << status;
}

TEST_F(DesktopAddonTest, ThePersonCanStopOneThatHangs) {
    UseExample(kPlain);
    QTimer stopping;
    QObject::connect(&stopping, &QTimer::timeout, &stopping, [&]() {
        if (auto* waiting = workspace.findChild<QProgressDialog*>(QStringLiteral("addonWaiting")); waiting && waiting->isVisible()) {
            stopping.stop();
            waiting->findChild<QPushButton*>()->click();
        }
    });
    stopping.start(20);
    Click(Id("hang"));
    EXPECT_NE(Error().find("has not changed"), std::string::npos) << Error();
    EXPECT_FALSE(Host().IsRunning("example"));
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_FALSE(session.CanUndo());
}

TEST_F(DesktopAddonTest, OneThatDoesNotEndIsEndedByForce) {
    UseExample(kPlain);
    Click(Id("stay"));
    ASSERT_TRUE(Host().IsRunning("example")) << Error();
    const auto removed = Plugins().Remove("example"); // Windows refuses this while the program runs.
    EXPECT_TRUE(removed) << removed.error;
    EXPECT_FALSE(Host().IsRunning("example"));
}

TEST_F(DesktopAddonTest, OtherLinesDoNoHarm) {
    UseExample(kPlain);
    Click(Id("noise"));
    EXPECT_EQ(session.ListBodies().size(), 1u) << Error();
}

TEST_F(DesktopAddonTest, PanelsShowWhatTheAddonDescribes) {
    UseExample(kPlain);
    Click(Id("panel"));
    EXPECT_TRUE(Error().empty()) << Error();
    QPointer<QDockWidget> dock = workspace.findChild<QDockWidget*>(QStringLiteral("addon.example.main"));
    ASSERT_NE(dock, nullptr);
    EXPECT_EQ(dock->windowTitle(), QStringLiteral("Example Panel"));
    auto* size = dock->findChild<QDoubleSpinBox*>(QStringLiteral("panel_size"));
    ASSERT_NE(size, nullptr);
    EXPECT_EQ(size->value(), 20.0);
    size->setValue(30.0);
    const auto table = [&]() {
        QTableWidget* shown = nullptr;
        for (auto* each : dock->findChildren<QTableWidget*>(QStringLiteral("panel_list"))) {
            shown = each->isHidden() ? shown : each; // The one before is deleted a moment later.
        }
        return shown;
    };
    ASSERT_NE(table(), nullptr);
    EXPECT_EQ(table()->item(1, 1)->text(), QStringLiteral("2.5"));
    table()->setCurrentCell(1, 0);

    dock->findChild<QPushButton*>(QStringLiteral("panel_more"))->click();
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_EQ(session.ListBodies().size(), 2u);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_FALSE(session.CanUndo()) << "a button is one undo step too";
    ASSERT_NE(table(), nullptr);
    EXPECT_EQ(table()->item(0, 1)->text(), QStringLiteral("4"));
    EXPECT_EQ(size->value(), 30.0) << "what the person entered stays";

    dock->findChild<QPushButton*>(QStringLiteral("panel_tell"))->click();
    EXPECT_NE(Error().find(R"(main tell {"count":4,"list":1,"size":30})"), std::string::npos) << Error();

    dock->hide();
    Click(Id("panel"));
    EXPECT_FALSE(dock->isHidden());
    Plugins().SetOn("example", false);
    EXPECT_TRUE(QTest::qWaitFor([&]() { return dock.isNull(); }, 5000));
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
            auto* list = window->findChild<QListWidget*>(QStringLiteral("pluginList"));
            const auto found = list->findItems(QStringLiteral("Example"), Qt::MatchStartsWith); // Those of SPARK3D are there too.
            ASSERT_EQ(found.size(), 1);
            auto* item = found.front();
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

TEST_F(DesktopAddonTest, AYesToScriptsIsNoYesToAProgram) {
    UseExample(kPlain);
    QFile manifest(PluginController::Folder() + QStringLiteral("/example/addon.json"));
    ASSERT_TRUE(manifest.open(QIODevice::ReadOnly));
    const QByteArray program = manifest.readAll();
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
    write("addon.json", program);
    Plugins().Refresh();
    EXPECT_FALSE(Plugins().IsOn("example"));
}

TEST_F(DesktopAddonTest, SaysWhatIsMissingOnThisComputer) {
    spark3d::services::plugins::Plugin addon;
    EXPECT_FALSE(AddonHost::WhyNotOnThisComputer(addon).isEmpty());
    addon.windowsProgram = "a.exe";
    addon.linuxProgram = "a";
    EXPECT_TRUE(AddonHost::WhyNotOnThisComputer(addon).isEmpty());
    addon.runsWith = "no-such-language";
    EXPECT_TRUE(AddonHost::WhyNotOnThisComputer(addon).contains(QStringLiteral("no-such-language")));

    UseExample(kPlain);
    QFile broken(PluginController::Folder() + QStringLiteral("/example/") + QFileInfo(QStringLiteral(SPARK3D_EXAMPLE_ADDON)).fileName());
    ASSERT_TRUE(broken.open(QIODevice::WriteOnly | QIODevice::Truncate));
    broken.write("\x01\x02 no program");
    broken.close();
    Click(Id("boxes"));
    EXPECT_NE(Error().find("could not start"), std::string::npos) << Error();
    EXPECT_FALSE(Host().IsRunning("example"));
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
    EXPECT_NE(call(QStringLiteral("panel.show"), QStringLiteral(R"({"id": "p"})")).find("items"), std::string::npos) << Error();
    EXPECT_NE(call(QStringLiteral("panel.show"), QStringLiteral(R"({"id": "p", "items": [{"kind": "wheel", "name": "a", "label": "A"}]})")).find("wheel"),
              std::string::npos) << Error();
    EXPECT_NE(call(QStringLiteral("panel.close"), QStringLiteral(R"({"id": "p"})")).find("no such panel"), std::string::npos) << Error();
    EXPECT_NE(call(QStringLiteral("document.export"), QStringLiteral(R"({"file": "box.step"})")).find("whole path"), std::string::npos) << Error();
#ifdef SPARK3D_HAS_PRESENTATION
    const QString file = QDir(source.path()).filePath(QStringLiteral("box.step"));
    EXPECT_NE(call(QStringLiteral("document.export"), QStringLiteral(R"({"file": "%1"})").arg(file)).find("leftOut"), std::string::npos) << Error();
    ASSERT_TRUE(QFile::exists(file));
    EXPECT_NE(call(QStringLiteral("document.import"), QStringLiteral(R"({"file": "%1"})").arg(file)).find("bodies"), std::string::npos) << Error();
#endif
    EXPECT_EQ(session.ListBodies().size(), 1u) << "the command says its answer as an error, so nothing stays";
}

TEST_F(DesktopAddonTest, TheSampleInCppWorks) {
    const QDir files(source.path());
    ASSERT_TRUE(QFile::copy(QStringLiteral(SPARK3D_ADDON_KIT "/samples/body-table/addon.json"), files.filePath(QStringLiteral("addon.json"))));
    for (const char* name : {"body_table.exe", "body_table"}) { // One of them is not for this computer.
        ASSERT_TRUE(QFile::copy(QStringLiteral(SPARK3D_SAMPLE_ADDON), files.filePath(QString::fromLatin1(name))));
    }
    UseFolder("body-table");
    Click(QStringLiteral("plugin.body-table.show"));
    const auto table = [&]() { // The add-on sends a new one after each change.
        const auto all = workspace.findChildren<QTableWidget*>(QStringLiteral("panel_bodies"));
        return all.isEmpty() ? nullptr : all.back();
    };
    ASSERT_NE(table(), nullptr) << Error();
    EXPECT_EQ(table()->rowCount(), 0);
    EXPECT_GE(table()->window()->findChild<QWidget*>(QStringLiteral("addon.body-table.table"))->width(), 260) << "wide enough to read";
    AddBox(20, 30, 40, {5, 0, 0});
    emit workspace.DocumentMutated();
    ASSERT_TRUE(QTest::qWaitFor([&]() { return table()->rowCount() == 1; }, 5000));
    EXPECT_EQ(table()->item(0, 1)->text(), QStringLiteral("24.00"));
    EXPECT_EQ(table()->item(0, 4)->text(), QStringLiteral("40.0"));

    ClickAndAccept(QStringLiteral("plugin.body-table.block"), {{"answer_room", 5}});
    ASSERT_EQ(session.ListBodies().size(), 2u) << Error();
    const auto bounds = session.ListBodies().back().bounds;
    EXPECT_NEAR(bounds.min.x, 0.0, 1e-3);
    EXPECT_NEAR(bounds.SizeZ(), 50.0, 1e-3);
}

TEST_F(DesktopAddonTest, TheSampleInPythonWorks) {
    spark3d::services::plugins::Plugin python;
    python.windowsProgram = python.linuxProgram = "a.py";
    python.runsWith = "python";
    if (!AddonHost::WhyNotOnThisComputer(python).isEmpty()) {
        GTEST_SKIP() << "This computer has no Python";
    }
    const QDir files(source.path());
    const QString kit = QStringLiteral(SPARK3D_ADDON_KIT);
    for (const char* name : {"/samples/blocks-from-table/addon.json", "/samples/blocks-from-table/blocks_from_table.py", "/python/spark3d_addon.py"}) {
        const QString from = kit + QLatin1String(name);
        ASSERT_TRUE(QFile::copy(from, files.filePath(QFileInfo(from).fileName())));
    }
    UseFolder("blocks-from-table");
    const auto run = [&](const QByteArray& lines) {
        QTemporaryDir other;
        const QString file = QDir(other.path()).filePath(QStringLiteral("table.csv"));
        QFile table(file);
        EXPECT_TRUE(table.open(QIODevice::WriteOnly));
        table.write(lines);
        table.close();
        QTimer choosing; // The dialog comes when the add-on asks for it.
        QObject::connect(&choosing, &QTimer::timeout, &choosing, [&]() {
            if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                choosing.stop();
                NameFile(*dialog, file);
                static_cast<QDialog*>(dialog)->accept();
            }
        });
        choosing.start(20);
        ClickAndAccept(QStringLiteral("plugin.blocks-from-table.add"), {{"answer_gap", 5}});
    };
    run("Plate;60;40;4\nBar;100;10;10\n");
    ASSERT_EQ(session.ListBodies().size(), 2u) << Error();
    EXPECT_NEAR(session.ListBodies().back().bounds.min.x, 65.0, 1e-3);
    run("Plate;60;40;4\nBar;long;10;10\n");
    EXPECT_NE(Error().find("Line 2"), std::string::npos) << Error();
    EXPECT_EQ(session.ListBodies().size(), 2u);
}
