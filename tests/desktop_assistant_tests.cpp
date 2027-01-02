// AI assistants that work on the open document.
#include "desktop_test_fixture.hpp"
#ifdef SPARK3D_HAS_PLUGINS
#include "plugin_controller.hpp"
#include "plugin_window.hpp"
#endif

#include "assistant_connection.hpp"
#include "assistant_paths.hpp"
#include "spark3d/services/mcp/bridge.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "spark3d/simulation/run_study.hpp"
#endif

#include <QEventLoop>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>

#include <filesystem>
#include <future>

using spark3d::ui::desktop::AssistantConnection;
#ifdef SPARK3D_HAS_PLUGINS
using spark3d::ui::desktop::PluginController;
#endif

namespace {

class DesktopAssistantTest : public DesktopWorkspaceTest {
protected:
    QTemporaryDir folder;
    std::filesystem::path connectionFile{folder.filePath(QStringLiteral("assistant.json")).toStdString()};
    bool named = qputenv("SPARK3D_CONNECTION_FILE", folder.filePath(QStringLiteral("assistant.json")).toLocal8Bit());
    AssistantConnection connection{session, [this]() { return busy; }, nullptr};
    QString busy;
    AssistantConnection* used = &connection;

    /// Sends a request as an AI program does, while the events of the window go on.
    QJsonObject Ask(const QString& method, const QJsonObject& params) {
        const QByteArray body = QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", params}}).toJson(QJsonDocument::Compact);
        QTcpSocket socket;
        socket.connectToHost(QStringLiteral("127.0.0.1"), static_cast<quint16>(used->Port()));
        socket.write("POST /mcp HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        EXPECT_TRUE(QTest::qWaitFor([&]() { return socket.state() == QAbstractSocket::UnconnectedState; }, 60000));
        const QByteArray reply = socket.readAll();
        return QJsonDocument::fromJson(reply.mid(reply.indexOf("\r\n\r\n") + 4)).object()[QStringLiteral("result")].toObject();
    }
    QJsonObject Use(const QString& tool, const QJsonObject& arguments) {
        return Ask(QStringLiteral("tools/call"), {{"name", tool}, {"arguments", arguments}});
    }
    static std::string Text(const QJsonObject& result) { return result["content"].toArray().last().toObject()["text"].toString().toStdString(); }
    static bool Worked(const QJsonObject& result) { return result.contains("isError") && !result["isError"].toBool(); }
    static QImage Image(const QJsonObject& result) {
        return QImage::fromData(QByteArray::fromBase64(result["content"].toArray().first().toObject()["data"].toString().toLatin1()));
    }
};

const QJsonObject kBox{{"type", "Box"}, {"dx", 30}, {"dy", 20}, {"dz", 10}};

/// Uses the connection of the workspace itself, which has the tools for files and drawings.
class DesktopAssistantFilesTest : public DesktopAssistantTest {
protected:
    void SetUp() override {
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Allow({folder.path()});
        Click(QStringLiteral("assistantButton"));
        auto* window = workspace.findChild<QDialog*>(QStringLiteral("assistantDialog"));
        ASSERT_NE(window, nullptr);
        window->close();
        used = workspace.findChild<AssistantConnection*>();
        ASSERT_NE(used, nullptr);
        ASSERT_TRUE(used->Start(0));
    }
    QTemporaryDir settings;
    static void Allow(const QStringList& folders, bool mayReplace = false) { spark3d::ui::desktop::FileRules{folders, mayReplace}.Save(); }
    QString Path(const char* name) const { return folder.filePath(QString::fromLatin1(name)); }
    QJsonObject Answer(const char* tool, const QJsonObject& arguments) {
        const auto result = Use(QString::fromLatin1(tool), arguments);
        EXPECT_TRUE(Worked(result)) << tool << ": " << Text(result);
        return QJsonDocument::fromJson(QByteArray::fromStdString(Text(result))).object();
    }
    /// Why a tool refused, or an empty text when it worked.
    std::string Refusal(const char* tool, const QJsonObject& arguments) {
        const auto result = Use(QString::fromLatin1(tool), arguments);
        return Worked(result) ? std::string() : Text(result);
    }
    static QByteArray Content(const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    /// A plate with a hole, saved as Plate.SPARK.
    void SavePlate() {
        Answer("run_script", {{"script", "const b = model.box(60, 40, 5).body; model.hole(b.face('top'), 6);"}});
        Answer("save_document", {{"file", Path("Plate")}});
    }
};

} // namespace

TEST_F(DesktopAssistantTest, AnAssistantBuildsAndLooks) {
    ASSERT_TRUE(connection.Start(0));
    int changes = 0;
    QObject::connect(&connection, &AssistantConnection::DocumentChanged, &connection, [&]() { ++changes; });
    EXPECT_FALSE(Worked(Use(QStringLiteral("look"), {}))) << "there is nothing to see yet";
    const auto added = Use(QStringLiteral("add_feature"), kBox);
    ASSERT_TRUE(Worked(added)) << Text(added);
    EXPECT_EQ(changes, 1);
    EXPECT_EQ(session.ListBodies().size(), 1u);

    const auto seen = Use(QStringLiteral("look"), {{"view", "top"}});
    ASSERT_TRUE(Worked(seen)) << Text(seen);
    const QImage plain = Image(seen);
    EXPECT_EQ(plain.size(), QSize(1024, 768));
    const auto top = Use(QStringLiteral("look"), {{"view", "top"}, {"highlight", QJsonArray{QString::fromStdString(session.ListFaces("body_1").back().id)}}});
    ASSERT_TRUE(Worked(top)) << Text(top);
    EXPECT_NE(Image(Use(QStringLiteral("look"), {{"view", "front"}, {"cut", "YZ"}, {"offset", 10}})), Image(Use(QStringLiteral("look"), {{"view", "front"}})));
    EXPECT_FALSE(Worked(Use(QStringLiteral("look"), {{"highlight", QJsonArray{QStringLiteral("body_1/face/none")}}})));
}

TEST_F(DesktopAssistantTest, AScriptIsOneStepAndTheUserCanWorkMeanwhile) {
    ASSERT_TRUE(connection.Start(0));
    const auto run = [this](const char* script) { return Use(QStringLiteral("run_script"), {{"script", script}}); };
    const auto made = run("const b = model.box(20, 20, 20).body; model.hole(b.face('top'), 5); print(b.faces().length);");
    ASSERT_TRUE(Worked(made)) << Text(made);
    EXPECT_EQ(Text(made), "7");
    EXPECT_EQ(session.ListFeatures().size(), 2u);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListFeatures().empty());

    const auto wrong = run("model.box(1, 1, 1);\nmodel.box(-1, 1, 1);");
    EXPECT_FALSE(Worked(wrong));
    EXPECT_NE(Text(wrong).find("Line 2"), std::string::npos) << Text(wrong);
    EXPECT_TRUE(session.ListFeatures().empty());

    // The user changes the part before the script ends, so its result would undo their work.
    QTimer::singleShot(300, [&]() { session.SetGlobalParameter("mine", "1"); });
    const auto late = run("const end = Date.now() + 1500; while (Date.now() < end) {} model.box(1, 1, 1);");
    EXPECT_FALSE(Worked(late));
    EXPECT_TRUE(session.ListFeatures().empty());
    EXPECT_EQ(session.ListGlobalParameters().size(), 1u);
}

TEST_F(DesktopAssistantTest, AnImportGetsItsFeatures) {
    const auto find = QStringLiteral("find_features");
    ASSERT_TRUE(connection.Start(0));
    ASSERT_TRUE(Worked(Use(QStringLiteral("run_script"), {{"script", "const b = model.box(60, 40, 10).body; model.hole(b.face('top'), 8);"}})));
    EXPECT_FALSE(Worked(Use(find, {}))) << "it was made here";
    const auto shape = session.GetBodyShape(session.ListBodies().front().id);
    ASSERT_TRUE(shape) << shape.error;
    const auto text = spark3d::kernel::KernelAdapter::SerializeBrep(shape.value);
    ASSERT_TRUE(text) << text.error;
    FeatureNode import;
    import.type = FeatureType::ImportedBody;
    import.outputBodyId = "imported";
    import.importedBrep = std::make_shared<const std::string>(text.value);
    ASSERT_TRUE(session.AddFeature(import).ok);
    const double volume = Volume("imported");
    EXPECT_FALSE(Worked(Use(find, {}))) << "there are two bodies";

    const auto found = Use(find, {{"body", "imported"}});
    ASSERT_TRUE(Worked(found)) << Text(found);
    const auto answer = QJsonDocument::fromJson(QByteArray::fromStdString(Text(found))).object();
    EXPECT_TRUE(answer["matches"].toBool()) << Text(found);
    EXPECT_EQ(answer["found"].toObject()["holes"].toInt(), 1);
    EXPECT_NEAR(Volume("imported"), volume, 1e-3);
    EXPECT_GT(session.ListFeatures().size(), 3u);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFeatures().size(), 3u);
}

TEST_F(DesktopAssistantTest, TheUserDecidesAboutChanges) {
    ASSERT_TRUE(connection.Start(0));
    busy = QStringLiteral("A sketch is open");
    EXPECT_EQ(Text(Use(QStringLiteral("add_feature"), kBox)), "A sketch is open");
    EXPECT_TRUE(Worked(Use(QStringLiteral("list_bodies"), {})));
    busy.clear();
    connection.SetReadOnly(true);
    EXPECT_FALSE(Worked(Use(QStringLiteral("add_feature"), kBox)));
    EXPECT_FALSE(Worked(Use(QStringLiteral("run_script"), {{"script", "model.box(1, 1, 1);"}})));
    EXPECT_TRUE(session.ListBodies().empty());
    connection.SetReadOnly(false);
    EXPECT_TRUE(Worked(Use(QStringLiteral("add_feature"), kBox)));
}

TEST_F(DesktopAssistantTest, StoppingEndsAScriptThatNeverEnds) {
    ASSERT_TRUE(connection.Start(0));
    const int port = connection.Port();
    QTimer::singleShot(500, [&]() { connection.Stop(); });
    EXPECT_FALSE(Worked(Use(QStringLiteral("run_script"), {{"script", "for (;;) {}"}})));
    EXPECT_FALSE(connection.IsRunning());
    EXPECT_TRUE(connection.Start(port)) << "the port is free again";
}

TEST_F(DesktopAssistantTest, StopEndsAScriptAndRefusesChangesUntilContinue) {
    ASSERT_TRUE(connection.Start(0));
    ASSERT_TRUE(Worked(Use(QStringLiteral("add_feature"), kBox)));
    // Continue comes at once, and the script ends all the same.
    QTimer::singleShot(500, [&]() {
        connection.Pause();
        connection.Continue();
    });
    const auto endless = Use(QStringLiteral("run_script"), {{"script", "model.box(5, 5, 5); for (;;) {}"}});
    EXPECT_FALSE(Worked(endless));
    EXPECT_NE(Text(endless).find("pressed Stop"), std::string::npos) << Text(endless);
    EXPECT_EQ(session.ListFeatures().size(), 1u);

    connection.Pause();
    EXPECT_NE(Text(Use(QStringLiteral("add_feature"), kBox)).find("pressed Stop"), std::string::npos);
    EXPECT_NE(Text(Use(QStringLiteral("run_script"), {{"script", "model.box(1, 1, 1);"}})).find("pressed Stop"), std::string::npos);
    EXPECT_TRUE(Worked(Use(QStringLiteral("list_bodies"), {}))) << "it can still look";
    EXPECT_EQ(session.ListFeatures().size(), 1u);
    connection.Continue();
    EXPECT_TRUE(Worked(Use(QStringLiteral("add_feature"), kBox)));

    connection.Pause();
    ASSERT_TRUE(connection.Start(0));
    EXPECT_FALSE(connection.IsPaused()) << "a new start begins afresh";
}

TEST_F(DesktopAssistantTest, AJobIsOneStepForUndo) {
    ASSERT_TRUE(connection.Start(0));
    const auto end = [this]() { return Text(Use(QStringLiteral("end_job"), {})); };
    const auto begin = [this]() { return Worked(Use(QStringLiteral("begin_job"), {{"name", "Plate"}})); };
    const auto addBox = [this]() { return Worked(Use(QStringLiteral("add_feature"), kBox)); };
    EXPECT_NE(end().find("No job"), std::string::npos);
    ASSERT_TRUE(session.SetGlobalParameter("mine", "1").ok);

    ASSERT_TRUE(begin());
    ASSERT_TRUE(addBox());
    ASSERT_TRUE(Worked(Use(QStringLiteral("run_script"), {{"script", "model.box(5, 5, 5);"}})));
    ASSERT_TRUE(Worked(Use(QStringLiteral("set_parameters"), {{"values", QJsonObject{{"a", 5}}}})));
    EXPECT_EQ(session.ListFeatures().size(), 2u) << "each change shows at once";
    EXPECT_NE(end().find("one step"), std::string::npos);
    EXPECT_EQ(session.ListFeatures().size(), 2u);
    const double volume = Volume("body_1");
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListFeatures().empty());
    EXPECT_EQ(session.ListGlobalParameters().size(), 1u) << "the work of the person before it stays";
    ASSERT_TRUE(session.Redo().ok);
    EXPECT_EQ(session.ListFeatures().size(), 2u);
    EXPECT_EQ(session.ListGlobalParameters().size(), 2u);
    EXPECT_DOUBLE_EQ(Volume("body_1"), volume);
    EXPECT_FALSE(session.CanRedo());

    ASSERT_TRUE(begin());
    EXPECT_NE(end().find("Nothing has changed"), std::string::npos);
}

TEST_F(DesktopAssistantTest, ChangesOfThePersonKeepTheStepsOfAJobApart) {
    ASSERT_TRUE(connection.Start(0));
    const auto addBox = [this]() { return Worked(Use(QStringLiteral("add_feature"), kBox)); };
    for (const bool isLast : {false, true}) {
        const auto count = session.ListFeatures().size();
        ASSERT_TRUE(Worked(Use(QStringLiteral("begin_job"), {{"name", "Plate"}})));
        ASSERT_TRUE(addBox());
        if (!isLast) {
            ASSERT_TRUE(session.SetGlobalParameter("mine", "1").ok);
        }
        ASSERT_TRUE(addBox());
        if (isLast) {
            ASSERT_TRUE(session.SetGlobalParameter("mine", "2").ok);
        }
        EXPECT_NE(Text(Use(QStringLiteral("end_job"), {})).find("separate"), std::string::npos);
        EXPECT_EQ(session.ListFeatures().size(), count + 2);
        ASSERT_TRUE(session.Undo().ok);
        EXPECT_EQ(session.ListFeatures().size(), count + (isLast ? 2 : 1));
        ASSERT_TRUE(session.Redo().ok);
    }
    // More than undo keeps
    ASSERT_TRUE(Worked(Use(QStringLiteral("begin_job"), {{"name", "Long"}})));
    for (int i = 0; i < 105; ++i) {
        ASSERT_TRUE(Worked(Use(QStringLiteral("set_parameters"), {{"values", QJsonObject{{"a", i}}}})));
    }
    const auto content = session.ContentId();
    EXPECT_NE(Text(Use(QStringLiteral("end_job"), {})).find("separate"), std::string::npos);
    EXPECT_EQ(session.ContentId(), content);
    EXPECT_FALSE(session.CanRedo());
}

TEST_F(DesktopAssistantTest, StopMakesOneStepOfTheJobSoFar) {
    ASSERT_TRUE(connection.Start(0));
    ASSERT_TRUE(Worked(Use(QStringLiteral("begin_job"), {{"name", "Boxes"}})));
    ASSERT_TRUE(Worked(Use(QStringLiteral("add_feature"), kBox)));
    ASSERT_TRUE(Worked(Use(QStringLiteral("add_feature"), kBox)));
    connection.Pause();
    EXPECT_EQ(session.ListFeatures().size(), 2u);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(DesktopAssistantTest, TheWindowTurnsTheConnectionOnAndOff) {
    QTcpServer other;
    ASSERT_TRUE(other.listen(QHostAddress::LocalHost, 0));
    Click(QStringLiteral("assistantButton"));
    auto* window = workspace.findChild<QDialog*>(QStringLiteral("assistantDialog"));
    ASSERT_NE(window, nullptr);
    EXPECT_FALSE(window->isModal());
    auto* port = window->findChild<QSpinBox*>(QStringLiteral("assistantPort"));
    auto* toggle = window->findChild<QPushButton*>(QStringLiteral("assistantToggle"));
    auto* message = window->findChild<QLabel*>(QStringLiteral("assistantMessage"));
    port->setValue(other.serverPort());
    toggle->click();
    EXPECT_TRUE(message->text().contains(QString::number(other.serverPort()))) << message->text().toStdString();
    EXPECT_EQ(toggle->text(), QStringLiteral("Turn On"));
    other.close();
    toggle->click();
    EXPECT_EQ(toggle->text(), QStringLiteral("Turn Off")) << message->text().toStdString();
    EXPECT_FALSE(port->isEnabled());
    toggle->click();
    EXPECT_TRUE(port->isEnabled());
    port->setValue(8765);
}

// The Claude desktop app starts a small program that passes the messages on.
TEST_F(DesktopAssistantTest, TheBridgeReachesTheRunningProgram) {
    const auto ask = [this](const char* method, const QJsonObject& params) {
        const auto message = QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", 7}, {"method", method}, {"params", params}}).toJson(QJsonDocument::Compact).toStdString();
        auto answer = std::async(std::launch::async, [this, message]() { return spark3d::services::mcp::Bridge(connectionFile).Answer(message); });
        EXPECT_TRUE(QTest::qWaitFor([&]() { return answer.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }, 60000));
        const auto reply = QJsonDocument::fromJson(QByteArray::fromStdString(answer.get())).object();
        EXPECT_EQ(reply["id"].toInt(), 7);
        return reply["result"].toObject();
    };
    ASSERT_TRUE(connection.Start(0));
    ASSERT_TRUE(std::filesystem::exists(connectionFile));
    const auto tools = ask("tools/list", {})["tools"].toArray();
    EXPECT_GT(tools.size(), 20);
    const auto built = ask("tools/call", {{"name", "add_feature"}, {"arguments", kBox}});
    EXPECT_TRUE(Worked(built)) << Text(built);
    EXPECT_EQ(session.ListBodies().size(), 1u);
    connection.Stop();

    // Closed: Claude still sees the tools, and hears what to do when it uses one.
    EXPECT_EQ(ask("tools/list", {})["tools"].toArray(), tools);
    EXPECT_FALSE(ask("initialize", {{"protocolVersion", "2025-06-18"}})["instructions"].toString().isEmpty());
    const auto refused = ask("tools/call", {{"name", "add_feature"}, {"arguments", kBox}});
    EXPECT_FALSE(Worked(refused));
    EXPECT_NE(Text(refused).find("open Spark Designer"), std::string::npos) << Text(refused);
}

TEST_F(DesktopAssistantFilesTest, TheStatusBarShowsWhoIsWorking) {
    auto* badge = workspace.findChild<QWidget*>(QStringLiteral("assistantBadge"));
    ASSERT_NE(badge, nullptr);
    auto* text = badge->findChild<QLabel*>(QStringLiteral("assistantBadgeText"));
    auto* button = badge->findChild<QToolButton*>(QStringLiteral("assistantStop"));
    EXPECT_FALSE(badge->isHidden());
    EXPECT_EQ(text->text(), QStringLiteral("AI program: ready"));

    Ask(QStringLiteral("initialize"), {{"clientInfo", QJsonObject{{"name", "<b>Helper</b>\n with a name that is far too long for the bar"}}}});
    EXPECT_TRUE(QTest::qWaitFor([&]() { return text->text().startsWith(QStringLiteral("<b>Helper</b> with")); })) << text->text().toStdString();
    EXPECT_EQ(text->textFormat(), Qt::PlainText);
    EXPECT_LT(text->text().size(), 45);
    Ask(QStringLiteral("initialize"), {{"clientInfo", QJsonObject{{"name", "helper"}, {"title", "Helper"}}}});
    EXPECT_TRUE(QTest::qWaitFor([&]() { return text->text() == QStringLiteral("Helper: ready"); })) << text->text().toStdString();

    Answer("add_feature", kBox);
    EXPECT_EQ(text->text(), QStringLiteral("Helper is working"));
    EXPECT_TRUE(QTest::qWaitFor([&]() { return text->text() == QStringLiteral("Helper: ready"); }, 10000));

    button->click();
    EXPECT_EQ(text->text(), QStringLiteral("Helper: stopped"));
    EXPECT_NE(Refusal("make_drawing", {}).find("pressed Stop"), std::string::npos);
    EXPECT_EQ(Answer("list_documents", {})["documents"].toArray().size(), 1);
    button->click();
    Answer("add_feature", kBox);

    used->Stop();
    EXPECT_TRUE(badge->isHidden());
}

TEST_F(DesktopAssistantFilesTest, ASavedJobStaysSaved) {
    Answer("add_feature", kBox);
    ASSERT_TRUE(Worked(Use(QStringLiteral("begin_job"), {{"name", "Plate"}})));
    Answer("add_feature", kBox);
    Answer("add_feature", kBox);
    Answer("save_document", {{"file", Path("Plate")}});
    ASSERT_FALSE(workspace.IsModified());
    EXPECT_NE(Text(Use(QStringLiteral("end_job"), {})).find("one step"), std::string::npos);
    EXPECT_FALSE(workspace.IsModified());
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFeatures().size(), 1u);
    EXPECT_TRUE(workspace.IsModified());
}

TEST_F(DesktopAssistantFilesTest, StopEndsWorkOnDrawings) {
    SavePlate();
    // Pressed while the call is on its way, in the thread of the server.
    auto stop = QObject::connect(used, &AssistantConnection::ToolStarted, used, [this]() { used->Pause(); }, Qt::DirectConnection);
    EXPECT_NE(Refusal("make_drawing", {}).find("pressed Stop"), std::string::npos);
    QObject::disconnect(stop);
    EXPECT_EQ(Answer("list_documents", {})["documents"].toArray().size(), 1) << "no empty drawing is left";
    used->Continue();
    Answer("make_drawing", {});

    stop = QObject::connect(used, &AssistantConnection::ToolStarted, used, [this]() { used->Pause(); }, Qt::DirectConnection);
    EXPECT_NE(Refusal("look_at_drawing", {}).find("pressed Stop"), std::string::npos) << "it waits for the views";
    QObject::disconnect(stop);
    EXPECT_EQ(Refusal("look_at_drawing", {}), std::string()) << "looking is allowed after Stop";
}

TEST_F(DesktopAssistantFilesTest, AnAssistantSeesWhatIsSelected) {
    Answer("add_feature", kBox);
    EXPECT_TRUE(Answer("list_selection", {})["selected"].toArray().isEmpty());
    const auto face = session.ListFaces("body_1").front().id;
    Select(face);
    const auto selected = Answer("list_selection", {})["selected"].toArray();
    ASSERT_EQ(selected.size(), 1);
    EXPECT_EQ(selected[0].toObject(), (QJsonObject{{"kind", "face"}, {"id", QString::fromStdString(face)}, {"body", "body_1"}}));
}

TEST_F(DesktopAssistantFilesTest, AnAssistantSavesTheDocument) {
    EXPECT_NE(Refusal("save_document", {}).find("no file yet"), std::string::npos);
    Answer("add_feature", kBox);
    const auto saved = Answer("save_document", {{"file", Path("Plate")}});
    EXPECT_EQ(QDir::fromNativeSeparators(saved["file"].toString()), Path("Plate.SPARK"));
    EXPECT_EQ(saved["kind"].toString(), QStringLiteral("part"));
    const auto first = Content(Path("Plate.SPARK"));
    EXPECT_EQ(saved["bytes"].toInt(), first.size());
    EXPECT_GT(first.size(), 0);
    EXPECT_FALSE(workspace.IsModified());

    // Without a name it goes into its own file, and naming that file is the same.
    Answer("add_feature", {{"type", "Sphere"}, {"radius", 50}});
    EXPECT_TRUE(workspace.IsModified());
    Answer("save_document", {});
    EXPECT_NE(Content(Path("Plate.SPARK")), first);
    Answer("save_document", {{"file", Path("Plate.SPARK")}});

    // A bare name goes beside it. A file of the person is only replaced when they want that.
    Answer("save_document", {{"file", "Second"}});
    EXPECT_TRUE(QFile::exists(Path("Second.SPARK")));
    EXPECT_NE(Refusal("save_document", {{"file", "Plate"}}).find("there already"), std::string::npos);
    Answer("save_document", {{"file", "Plate"}, {"replace", true}});
}

TEST_F(DesktopAssistantFilesTest, OnlySensiblePlacesAreWritten) {
    Answer("add_feature", kBox);
    for (const char* tool : {"save_document", "export_model"}) {
        const auto refused = [&](const QString& file) { return Refusal(tool, {{"file", file}}); };
        EXPECT_NE(refused(QStringLiteral("//server/share/a.step")).find("other computers"), std::string::npos) << tool;
        EXPECT_NE(refused(QStringLiteral("\\\\server\\share\\a.step")).find("other computers"), std::string::npos) << tool;
        // Windows can take the start out of these, and then a server is left.
        EXPECT_FALSE(refused(QStringLiteral("/.//server/share/a.step")).empty()) << tool;
        EXPECT_FALSE(refused(QStringLiteral("/x/..//server/share/a.step")).empty()) << tool;
        EXPECT_NE(refused(QStringLiteral("some/folder/a.step")).find("whole path"), std::string::npos) << tool;
        EXPECT_NE(refused(Path("missing/a.step")).find("no folder"), std::string::npos) << tool;
        EXPECT_NE(refused(Path("a?.step")).find("cannot be the name"), std::string::npos) << tool;
        EXPECT_NE(refused(QString()).find("cannot be the name"), std::string::npos) << tool;
    }
    EXPECT_FALSE(QDir(folder.path()).exists(QStringLiteral("missing")));
}

TEST_F(DesktopAssistantFilesTest, OnlyAllowedFoldersAreWritten) {
    const QTemporaryDir other;
    const auto elsewhere = [&](const char* name) { return other.filePath(QString::fromLatin1(name)); };
    ASSERT_TRUE(QDir(folder.path()).mkpath(QStringLiteral("inner")) && QDir(other.path()).mkpath(QStringLiteral("inner")));
    SavePlate();
    Allow({});
    EXPECT_NE(Refusal("export_model", {{"file", elsewhere("a.step")}}).find("does not allow writing"), std::string::npos);
    EXPECT_NE(Refusal("save_document", {{"file", elsewhere("a")}}).find("does not allow writing"), std::string::npos);
    EXPECT_NE(Refusal("save_document", {{"file", folder.path() + QStringLiteral("/../a")}}).find("does not allow writing"), std::string::npos);
    EXPECT_TRUE(QDir(other.path()).entryList(QDir::Files).isEmpty());
    // The folder of the document counts, with the folders inside.
    Answer("export_model", {{"file", Path("a.step")}});
    Answer("export_model", {{"file", Path("inner/a.step")}});
    // A folder whose name only begins the same does not.
    Allow({elsewhere("inn")});
    EXPECT_FALSE(Refusal("export_model", {{"file", elsewhere("inner/a.step")}}).empty());
    Allow({other.path()});
    Answer("export_model", {{"file", elsewhere("inner/a.step")}});

    // Links do not lead out.
    Allow({});
    const QTemporaryDir secret;
    if (QFile::link(secret.path(), Path("way")) && QFileInfo(Path("way")).isDir()) {
        EXPECT_NE(Refusal("export_model", {{"file", Path("way/a.step")}}).find("does not allow writing"), std::string::npos);
        ASSERT_TRUE(QFile::link(secret.filePath(QStringLiteral("b.step")), Path("b.step")));
        EXPECT_NE(Refusal("export_model", {{"file", Path("b.step")}, {"replace", true}}).find("is a link"), std::string::npos);
        EXPECT_TRUE(QDir(secret.path()).entryList(QDir::Files).isEmpty());
    }
}

TEST_F(DesktopAssistantFilesTest, OnlyItsOwnFilesAreReplaced) {
    SavePlate();
    const auto write = [this](const char* name) {
        QFile file(Path(name));
        EXPECT_TRUE(file.open(QIODevice::WriteOnly) && file.write("of the person") > 0);
    };
    const QJsonObject again{{"file", Path("a.step")}, {"replace", true}};
    write("a.step");
    EXPECT_NE(Refusal("export_model", again).find("did not make"), std::string::npos);
    EXPECT_EQ(Content(Path("a.step")), "of the person");
    Allow({}, true);
    Answer("export_model", again);
    Allow({});
    Answer("export_model", again); // Its own by now
    write("a.step");
    EXPECT_NE(Refusal("export_model", again).find("did not make"), std::string::npos) << "the person changed it since";
    Answer("save_document", {}); // The file of the document itself

    Answer("export_model", {{"file", Path("b.step")}});
    ASSERT_TRUE(used->Start(0));
    EXPECT_FALSE(Refusal("export_model", {{"file", Path("b.step")}, {"replace", true}}).empty()) << "a new start forgets";
}

TEST_F(DesktopAssistantFilesTest, ThePersonChoosesTheFolders) {
    using spark3d::ui::desktop::FileRules;
    Allow({});
    auto* window = workspace.findChild<QDialog*>(QStringLiteral("assistantDialog"));
    auto* list = window->findChild<QListWidget*>(QStringLiteral("assistantFolders"));
    auto* remove = window->findChild<QPushButton*>(QStringLiteral("assistantRemoveFolder"));
    list->clear();
    const auto add = [&]() {
        QTimer::singleShot(200, window, [&]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            NameFile(*dialog, folder.path());
            static_cast<QDialog*>(dialog)->accept(); // Not public in QFileDialog
        });
        window->findChild<QPushButton*>(QStringLiteral("assistantAddFolder"))->click();
    };
    add();
    add(); // Twice is once.
    EXPECT_EQ(FileRules::Saved().folders, QStringList{folder.path()});
    window->findChild<QCheckBox*>(QStringLiteral("assistantReplace"))->setChecked(true);
    EXPECT_TRUE(FileRules::Saved().mayReplace);
    EXPECT_EQ(FileRules::Saved().folders.size(), 1);
    list->setCurrentRow(0);
    EXPECT_TRUE(remove->isEnabled());
    remove->click();
    EXPECT_TRUE(FileRules::Saved().folders.isEmpty());
    EXPECT_FALSE(remove->isEnabled());
}

TEST_F(DesktopAssistantFilesTest, FilesOfAVaultHaveToBeCheckedOut) {
    if (!workspace.findChild<QToolButton*>(QStringLiteral("pdmConnectButton"))) {
        GTEST_SKIP() << "built without PDM";
    }
    Answer("add_feature", kBox);
    const auto write = [this](const char* name, const QByteArray& content) {
        QFile file(Path(name));
        EXPECT_TRUE(file.open(QIODevice::WriteOnly) && file.write(content) == content.size());
    };
    write("a.step", "from the vault");
    write("a.SPARK", "from the vault");
    Allow({folder.path()}, true);
    write(".spark3d-pdm.json", R"({"name": "Shop", "files": {"1": {"path": "a.step"}, "2": {"path": "a.SPARK"}}})");
    EXPECT_NE(Refusal("export_model", {{"file", Path("a.step")}, {"replace", true}}).find("vault"), std::string::npos);
    EXPECT_NE(Refusal("save_document", {{"file", Path("a.SPARK")}, {"replace", true}}).find("vault"), std::string::npos);
    EXPECT_EQ(Content(Path("a.step")), "from the vault");
    EXPECT_EQ(Content(Path("a.SPARK")), "from the vault");
    write(".spark3d-pdm.json", R"({"name": "Shop", "files": {"1": {"path": "a.step", "checkedOut": true}}})");
    Answer("export_model", {{"file", Path("a.step")}, {"replace", true}});
    EXPECT_NE(Content(Path("a.step")), "from the vault");
}

TEST_F(DesktopAssistantFilesTest, AnAssistantBuildsAnAssembly) {
    EXPECT_NE(Refusal("place_part", {{"part", "Plate"}}), "") << "a part is shown";
    SavePlate();
    EXPECT_EQ(Answer("new_document", {{"kind", "assembly"}})["kind"], "assembly");
    EXPECT_TRUE(session.ListFeatures().empty());

    const auto first = Answer("place_part", {{"part", "Plate"}});
    EXPECT_TRUE(first["grounded"].toBool());
    EXPECT_EQ(first["name"], "Plate:1");
    const auto second = Answer("place_part", {{"part", Path("Plate.SPARK")}, {"name", "Lid"}, {"position", QJsonArray{0, 0, 50}}});
    EXPECT_FALSE(second["grounded"].toBool());
    EXPECT_EQ(second["name"], "Lid");
    ASSERT_EQ(session.ListBodies().size(), 2u);
    EXPECT_NEAR(session.ListBodies().back().bounds.min.z, 50.0, 1e-6);
    Answer("save_document", {{"file", Path("Both")}});

    EXPECT_NE(Refusal("place_part", {{"part", "Nothing"}}), "");
    EXPECT_NE(Refusal("place_part", {{"part", "Plate"}, {"position", QJsonArray{1, 2}}}), "");
    EXPECT_NE(Refusal("place_part", {{"part", "Both"}}), "") << "an assembly in itself";
    EXPECT_NE(Refusal("place_part", {{"part", "//server/share/Plate.SPARK"}}), "");
    Answer("show_document", {{"document", "Plate"}});
    Answer("add_feature", kBox);
    Answer("show_document", {{"document", "Both"}});
    EXPECT_NE(Refusal("place_part", {{"part", "Plate"}}).find("save_document"), std::string::npos) << "its file is older";
}

TEST_F(DesktopAssistantFilesTest, AnAssistantImportsAFile) {
    SavePlate();
    Answer("export_model", {{"file", Path("Plate.step")}});
    Answer("export_model", {{"file", Path("Plate.stl")}});
    Answer("new_document", {{"kind", "part"}});
    EXPECT_EQ(Answer("import_file", {{"file", Path("Plate.step")}})["bodies"].toArray().size(), 1);
    ASSERT_EQ(session.ListBodies().size(), 1u);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListBodies().empty()) << "one step for undo";

    EXPECT_NE(Refusal("import_file", {{"file", Path("Plate.stl")}}).find("mesh"), std::string::npos);
    EXPECT_NE(Refusal("import_file", {{"file", "Plate.step"}}), "") << "not a whole path";
    EXPECT_NE(Refusal("import_file", {{"file", Path("None.step")}}), "");
}

TEST_F(DesktopAssistantFilesTest, AnAssistantExportsTheModel) {
    EXPECT_NE(Refusal("export_model", {{"file", Path("a.step")}}).find("no body"), std::string::npos);
    Answer("add_feature", kBox);
    Answer("add_feature", {{"type", "Cylinder"}, {"radius", 5}, {"height", 50}});
    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 2u);
    for (const char* name : {"a.step", "a.stl", "a.3mf", "a.glb", "a.iges"}) {
        const auto written = Answer("export_model", {{"file", Path(name)}});
        EXPECT_EQ(written["bodies"].toInt(), 2) << name;
        EXPECT_GT(Content(Path(name)).size(), 100) << name;
    }
    EXPECT_TRUE(Content(Path("a.step")).startsWith("ISO-10303-21"));
    const auto one = Answer("export_model", {{"file", Path("one.stl")}, {"bodies", QJsonArray{QString::fromStdString(bodies.front().id)}}});
    EXPECT_EQ(one["bodies"].toInt(), 1);
    EXPECT_LT(Content(Path("one.stl")).size(), Content(Path("a.stl")).size());

    EXPECT_NE(Refusal("export_model", {{"file", Path("a.step")}}).find("there already"), std::string::npos);
    Answer("export_model", {{"file", Path("a.step")}, {"replace", true}});
    EXPECT_NE(Refusal("export_model", {{"file", Path("b.step")}, {"bodies", QJsonArray{"nobody"}}}).find("nobody"), std::string::npos);
    EXPECT_NE(Refusal("export_model", {{"file", Path("b.pdf")}}).find("export_drawing"), std::string::npos);
    EXPECT_FALSE(QFile::exists(Path("b.step")));
    EXPECT_TRUE(workspace.IsModified()) << "an export does not save the document";
}

#ifdef SPARK3D_HAS_BUILDINGS
TEST_F(DesktopAssistantFilesTest, AnAssistantPlansABuilding) {
    EXPECT_NE(Refusal("look_at_building", {}).find("no building"), std::string::npos);
    const QJsonArray steps{QJsonObject{{"do", "wall"}, {"name", "South"}, {"from", QJsonArray{0, 0}}, {"to", QJsonArray{6000, 0}}},
                           QJsonObject{{"do", "door"}, {"wall", "South"}, {"offset", 2000}}};
    Answer("change_building", {{"steps", steps}});
    EXPECT_EQ(Answer("look_at_building", {})["parts"].toArray().size(), 2);
    EXPECT_NE(Refusal("change_building", {{"steps", QJsonArray{QJsonObject{{"do", "delete"}, {"part", "North"}}}}}).find("Step 1"), std::string::npos);
    EXPECT_EQ(Refusal("check_building", {{"check", "collisions"}}), "");
    Answer("save_building", {{"file", Path("house.ifc")}});
    EXPECT_TRUE(Content(Path("house.ifc")).startsWith("ISO-10303-21;"));
    EXPECT_NE(Refusal("save_building", {{"file", Path("house.exe")}}).find("end in"), std::string::npos);
    EXPECT_NE(Refusal("save_building", {{"file", QDir::rootPath() + QStringLiteral("house.ifc")}}), "") << "not a folder that is allowed";
    ASSERT_TRUE(session.Undo().ok);
    workspace.RefreshFromDocument();
    EXPECT_NE(Refusal("look_at_building", {}).find("no building"), std::string::npos) << "one step for undo";
}
#endif

TEST_F(DesktopAssistantFilesTest, AnAssistantMakesADrawing) {
    Answer("add_feature", kBox);
    EXPECT_NE(Refusal("make_drawing", {}).find("save_document"), std::string::npos);
    EXPECT_EQ(Answer("list_documents", {})["documents"].toArray().size(), 1);
    ASSERT_TRUE(session.Undo().ok);
    SavePlate();
    EXPECT_NE(Refusal("look_at_drawing", {}).find("no drawing"), std::string::npos);
    EXPECT_NE(Refusal("export_drawing", {{"file", Path("a.pdf")}}).find("no drawing"), std::string::npos);

    const auto made = Answer("make_drawing", {{"paper", "A3"}, {"standard", "ISO"}, {"projection", "first angle"}, {"title", "Base plate"}, {"notes", QJsonArray{"Break sharp edges", "Aluminum"}}});
    EXPECT_EQ(made["paper_mm"].toArray(), (QJsonArray{420, 297}));
    EXPECT_GE(made["views"].toArray().size(), 3);
    EXPECT_EQ(made["views"].toArray().first().toObject()["kind"].toString(), QStringLiteral("base"));
    EXPECT_GT(made["dimensions"].toInt(), 1);
    EXPECT_EQ(made["hole_notes"].toInt(), 1);

    const auto seen = Use(QStringLiteral("look_at_drawing"), {});
    ASSERT_TRUE(Worked(seen)) << Text(seen);
    const QImage sheet = Image(seen);
    EXPECT_EQ(sheet.width(), 1600);
    const auto inked = [](const QImage& image) {
        int count = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                count += image.pixelColor(x, y).lightness() < 128 ? 1 : 0;
            }
        }
        return count;
    };
    EXPECT_GT(inked(sheet), 2000);
    const auto corner = Use(QStringLiteral("look_at_drawing"), {{"area", QJsonArray{10, 10, 110, 60}}});
    ASSERT_TRUE(Worked(corner)) << Text(corner);
    EXPECT_EQ(Image(corner).size(), QSize(1600, 800));
    EXPECT_GT(inked(Image(corner)), 500) << "the notes are there";
    EXPECT_FALSE(Worked(Use(QStringLiteral("look_at_drawing"), {{"sheet", 2}})));
    EXPECT_FALSE(Worked(Use(QStringLiteral("look_at_drawing"), {{"area", QJsonArray{10, 10, 5, 5}}})));

    // One sheet more, then everything goes into files.
    const auto second = Answer("make_drawing", {{"dimensions", false}, {"sheet_name", "Without sizes"}});
    EXPECT_EQ(second["sheet"].toInt(), 2);
    EXPECT_EQ(second["all_sheets"].toArray().last().toString(), QStringLiteral("Without sizes"));
    EXPECT_NE(Refusal("make_drawing", {{"standard", "ASME"}}), "");
    const auto pdf = Answer("export_drawing", {{"file", Path("Plate.pdf")}});
    EXPECT_EQ(pdf["sheets"].toInt(), 2);
    EXPECT_TRUE(Content(Path("Plate.pdf")).startsWith("%PDF"));
    EXPECT_EQ(Answer("export_drawing", {{"file", "One.pdf"}, {"sheet", 1}})["sheets"].toInt(), 1);
    EXPECT_TRUE(QFile::exists(Path("One.pdf"))) << "beside the model";
    Answer("export_drawing", {{"file", Path("Plate.dxf")}, {"sheet", 1}});
    EXPECT_TRUE(Content(Path("Plate.dxf")).contains("Break sharp edges"));
    EXPECT_NE(Refusal("export_drawing", {{"file", Path("Plate.dxf")}}).find("there already"), std::string::npos);
    EXPECT_NE(Refusal("export_drawing", {{"file", Path("Plate.step")}}).find(".dwg"), std::string::npos);
    EXPECT_NE(Refusal("export_model", {{"file", Path("Plate.step")}}).find("show_document"), std::string::npos);
    workspace.SetDwgProgram("no-such-program");
    EXPECT_NE(Refusal("export_drawing", {{"file", Path("Plate.dwg")}}), "");
    EXPECT_FALSE(QFile::exists(Path("Plate.dwg")));
#ifdef SPARK3D_DWG_PROGRAM
    workspace.SetDwgProgram(SPARK3D_DWG_PROGRAM);
    Answer("export_drawing", {{"file", Path("Plate.dwg")}, {"sheet", 1}});
    EXPECT_TRUE(Content(Path("Plate.dwg")).startsWith("AC10"));
#endif

    // The drawing is a document of its own.
    const auto saved = Answer("save_document", {{"file", "Plate"}});
    EXPECT_EQ(QDir::fromNativeSeparators(saved["file"].toString()), Path("Plate.SPARK/drawings/Plate.SPARK"));
    auto all = Answer("list_documents", {})["documents"].toArray();
    ASSERT_EQ(all.size(), 2);
    EXPECT_EQ(all[0].toObject()["kind"].toString(), QStringLiteral("part"));
    EXPECT_EQ(all[1].toObject()["kind"].toString(), QStringLiteral("drawing"));
    EXPECT_TRUE(all[1].toObject()["shown"].toBool());
    EXPECT_FALSE(all[1].toObject()["unsaved_changes"].toBool());
    EXPECT_NE(Refusal("show_document", {{"document", "Nothing"}}).find("list_documents"), std::string::npos);
    Answer("show_document", {{"document", Path("Plate.SPARK")}});
    EXPECT_EQ(session.ListBodies().size(), 1u);
}

TEST_F(DesktopAssistantFilesTest, ThePersonDecidesAboutFiles) {
    SavePlate();
    used->SetReadOnly(true);
    for (const auto& [tool, arguments] : {std::pair{"save_document", QJsonObject{}}, std::pair{"export_model", QJsonObject{{"file", Path("a.step")}}}, std::pair{"make_drawing", QJsonObject{}},
                                          std::pair{"export_drawing", QJsonObject{{"file", Path("a.pdf")}}}, std::pair{"show_document", QJsonObject{{"document", "Plate"}}}}) {
        EXPECT_NE(Refusal(tool, arguments).find("looking"), std::string::npos) << tool;
    }
    EXPECT_EQ(Answer("list_documents", {})["documents"].toArray().size(), 1);
    used->SetReadOnly(false);
    EXPECT_EQ(QDir(folder.path()).entryList({QStringLiteral("a.*")}, QDir::Files).size(), 0);

    // A window that waits for an answer is not disturbed.
    QDialog question(&workspace);
    question.setModal(true);
    question.show();
    EXPECT_NE(Refusal("save_document", {}).find("window is open"), std::string::npos);
    question.close();
    Answer("save_document", {});
}

TEST_F(DesktopAssistantFilesTest, ASheetShowsSomeOfTheBodies) {
    SavePlate();
    Answer("add_feature", kBox);
    Answer("save_document", {{"file", "Two bodies"}});
    const auto body = QString::fromStdString(session.ListBodies()[1].id);
    const auto step = QString::fromStdString(session.ListFeatures().back().name);
    EXPECT_EQ(Answer("make_drawing", {})["bodies"].toInt(), 2);
    EXPECT_EQ(Answer("make_drawing", {{"bodies", QJsonArray{body}}, {"sheet_name", "Box"}})["bodies"].toInt(), 1);
    EXPECT_EQ(Answer("make_drawing", {{"bodies", QJsonArray{step}}})["bodies"].toInt(), step.isEmpty() ? 0 : 1) << "by the step that made it";
    EXPECT_NE(Refusal("make_drawing", {{"bodies", QJsonArray{"Leg"}}}).find("The bodies are"), std::string::npos);
    EXPECT_NE(Refusal("make_drawing", {{"bodies", QJsonArray{}}}).find("at least one"), std::string::npos);
    EXPECT_EQ(Answer("export_drawing", {{"file", "Some.pdf"}})["sheets"].toInt(), 3);
}

TEST_F(DesktopAssistantFilesTest, OneDrawingShowsSeveralModels) {
    SavePlate();
    Answer("add_feature", kBox);
    Answer("save_document", {{"file", "Two bodies"}});
    Answer("make_drawing", {});
    EXPECT_NE(Refusal("make_drawing", {{"model", "Plat"}}).find("no saved part"), std::string::npos);
    EXPECT_NE(Refusal("make_drawing", {{"model", "//server/share/Plate.SPARK"}}).find("no saved part"), std::string::npos);
    EXPECT_EQ(Answer("list_documents", {})["documents"].toArray().size(), 2);
    EXPECT_EQ(Answer("make_drawing", {{"model", Path("Plate.SPARK")}, {"sheet_name", "Plate"}})["hole_notes"].toInt(), 1);
    EXPECT_EQ(Answer("make_drawing", {{"model", "Two bodies"}})["sheet"].toInt(), 3);
    EXPECT_EQ(Answer("export_drawing", {{"file", "All.pdf"}})["sheets"].toInt(), 3);
}

#ifdef SPARK3D_HAS_MOTION
TEST_F(DesktopAssistantFilesTest, MotionStudiesAreSetUpAndExplained) {
    const auto id = Answer("set_motion_study", {{"study", QJsonObject{{"seconds", 0.5}, {"drivers", QJsonArray{QJsonObject{{"kind", "force"}, {"value", 5}}}}}}})["id"].toInt();
    const auto listed = Answer("list_motion_studies", {})["studies"].toArray();
    ASSERT_EQ(listed.size(), 1);
    EXPECT_EQ(listed[0].toObject()["drivers"].toArray()[0].toObject()["name"].toString(), QStringLiteral("Force 1"));
    Answer("set_motion_study", {{"study", QJsonObject{{"id", id}, {"name", "Fall"}}}});
    EXPECT_EQ(Answer("list_motion_studies", {})["studies"].toArray()[0].toObject()["seconds"].toDouble(), 0.5) << "the rest stays";
    EXPECT_NE(Refusal("set_motion_study", {{"study", QJsonObject{{"seconds", 9000}}}}), "");
    EXPECT_NE(Refusal("run_motion_study", {{"id", 77}}).find("no motion study"), std::string::npos);
    EXPECT_NE(Refusal("run_motion_study", {{"id", id}}), "") << "there are no parts";
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.Record("motion_studies").empty());
}
#endif

#ifdef SPARK3D_HAS_SIMULATION
TEST_F(DesktopAssistantFilesTest, StudiesAreSetUpAndSolved) {
    Answer("add_feature", kBox);
    const auto id = session.ListBodies()[0].id;
    QString left;
    QString right;
    for (const auto& face : session.ListFaces(id)) {
        left = face.info.normal.x < -0.9 ? QString::fromStdString(face.id) : left;
        right = face.info.normal.x > 0.9 ? QString::fromStdString(face.id) : right;
    }
    const auto made = Answer("set_study", {{"study", QJsonObject{{"name", "Shelf"}}}});
    EXPECT_FALSE(made["missing"].toString().isEmpty());
    const int study = made["id"].toInt();
    const auto ready = Answer("set_study", {{"study", QJsonObject{{"id", study},
                                                                  {"supports", QJsonArray{QJsonObject{{"kind", "fixed"}, {"faces", QJsonArray{left}}}}},
                                                                  {"loads", QJsonArray{QJsonObject{{"kind", "force"}, {"magnitude", 10}, {"faces", QJsonArray{right}}, {"direction", QJsonArray{0, 0, -1}}}}}}}});
    EXPECT_EQ(ready["missing"].toString(), "");
    const auto listed = Answer("list_studies", {})["studies"].toArray();
    ASSERT_EQ(listed.size(), 1);
    EXPECT_EQ(listed[0].toObject()["name"].toString(), "Shelf");
    EXPECT_EQ(listed[0].toObject()["loads"].toArray()[0].toObject()["along"].toString(), "vector");
    EXPECT_NE(Refusal("set_study", {{"study", QJsonObject{{"id", study}, {"material", QJsonObject{{"name", "Cheese"}}}}}}).find("Cheese"), std::string::npos);
    EXPECT_NE(Refusal("set_study", {{"study", QJsonObject{{"id", study}, {"body", "none"}}}}), "");
    EXPECT_NE(Refusal("solve_study", {{"id", 77}}).find("no study"), std::string::npos);
    if (spark3d::simulation::SolverIsInstalled()) {
        const auto solved = Answer("solve_study", {{"id", study}});
        EXPECT_EQ(solved["verdict"].toString(), "good");
        EXPECT_FALSE(solved["steps"].toArray().isEmpty());
    }
}
#endif

#ifdef SPARK3D_HAS_PLUGINS
TEST_F(DesktopAssistantFilesTest, PluginsThatAreOnCanBeUsed) {
    auto& plugins = *workspace.findChild<PluginController*>(QStringLiteral("pluginController"));
    for (const auto& sample : spark3d::ui::desktop::PluginSamples()) {
        ASSERT_TRUE(plugins.Add(sample));
    }
    const QJsonObject tray{{"addon", "divided-tray"}, {"command", "make"}, {"values", QJsonObject{{"rows", 1}}}};
    EXPECT_TRUE(Answer("list_addons", {})["addons"].toArray().isEmpty()) << "none is on";
    EXPECT_NE(Refusal("run_addon", tray).find("switch them on"), std::string::npos);
    plugins.SetOn("divided-tray", true);
    const auto listed = Answer("list_addons", {})["addons"].toArray();
    ASSERT_EQ(listed.size(), 1);
    EXPECT_EQ(listed[0].toObject()["commands"].toArray()[0].toObject()["fields"].toArray().size(), 6);

    EXPECT_NE(Refusal("run_addon", {{"addon", "divided-tray"}, {"command", "make"}, {"values", QJsonObject{{"rows", 0}}}}).find("rows"), std::string::npos);
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_EQ(Refusal("run_addon", tray), "");
    EXPECT_EQ(session.ListBodies().size(), 1u);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListBodies().empty());

    plugins.SetOn("gridfinity", true);
    const QJsonObject bin{{"addon", "gridfinity"}, {"command", "bin"}, {"values", QJsonObject{{"width", 1}}}};
    EXPECT_EQ(Refusal("run_addon", bin), "") << "one that comes with Spark Designer";
    EXPECT_FALSE(session.ListBodies().empty());
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListBodies().empty());
    used->SetReadOnly(true);
    EXPECT_NE(Refusal("run_addon", tray), "");
}
#endif
