// AI assistants that work on the open document.
#include "desktop_test_fixture.hpp"

#include "assistant_connection.hpp"
#include "spark3d/services/mcp/bridge.hpp"

#include <QEventLoop>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPlainTextEdit>
#include <QTcpServer>
#include <QTcpSocket>

#include <filesystem>
#include <future>

using spark3d::ui::desktop::AssistantConnection;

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
        Click(QStringLiteral("assistantButton"));
        auto* window = workspace.findChild<QDialog*>(QStringLiteral("assistantDialog"));
        ASSERT_NE(window, nullptr);
        window->close();
        used = workspace.findChild<AssistantConnection*>();
        ASSERT_NE(used, nullptr);
        ASSERT_TRUE(used->Start(0));
    }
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
    EXPECT_NE(Text(refused).find("open SPARK3D"), std::string::npos) << Text(refused);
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

TEST_F(DesktopAssistantFilesTest, StopEndsADrawingAndLeavesNoEmptyOne) {
    SavePlate();
    // Pressed as soon as the drawing has its tab, while its views are still being worked out.
    QTimer watch;
    bool isPressed = false;
    QObject::connect(&watch, &QTimer::timeout, &watch, [&]() {
        if (!isPressed && workspace.findChildren<QToolButton*>(QStringLiteral("closeDocumentTab")).size() > 1) {
            isPressed = true;
            used->Pause();
        }
    });
    watch.start(1);
    const auto reason = Refusal("make_drawing", {});
    if (!isPressed || reason.empty()) {
        GTEST_SKIP() << "the drawing was finished before Stop";
    }
    EXPECT_NE(reason.find("pressed Stop"), std::string::npos) << reason;
    EXPECT_EQ(Answer("list_documents", {})["documents"].toArray().size(), 1);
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
    write(".spark3d-pdm.json", R"({"name": "Shop", "files": {"1": {"path": "a.step"}, "2": {"path": "a.SPARK"}}})");
    EXPECT_NE(Refusal("export_model", {{"file", Path("a.step")}, {"replace", true}}).find("vault"), std::string::npos);
    EXPECT_NE(Refusal("save_document", {{"file", Path("a.SPARK")}, {"replace", true}}).find("vault"), std::string::npos);
    EXPECT_EQ(Content(Path("a.step")), "from the vault");
    EXPECT_EQ(Content(Path("a.SPARK")), "from the vault");
    write(".spark3d-pdm.json", R"({"name": "Shop", "files": {"1": {"path": "a.step", "checkedOut": true}}})");
    Answer("export_model", {{"file", Path("a.step")}, {"replace", true}});
    EXPECT_NE(Content(Path("a.step")), "from the vault");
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
    EXPECT_EQ(QDir::fromNativeSeparators(saved["file"].toString()), Path("Plate.SPARKD"));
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
