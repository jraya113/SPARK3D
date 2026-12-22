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

    /// Sends a request as an AI program does, while the events of the window go on.
    QJsonObject Ask(const QString& method, const QJsonObject& params) {
        const QByteArray body = QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", params}}).toJson(QJsonDocument::Compact);
        QTcpSocket socket;
        socket.connectToHost(QStringLiteral("127.0.0.1"), static_cast<quint16>(connection.Port()));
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
