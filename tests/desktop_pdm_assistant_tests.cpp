// AI assistants that look into the vault, with the window and a real server.
#include "assistant_connection.hpp"
#include "assistant_vault.hpp"
#include "desktop_pdm_fixture.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpSocket>

namespace {

using spark3d::ui::desktop::AssistantConnection;

class DesktopPdmAssistantTest : public DesktopPdmTest {
protected:
    void SetUp() override {
        connection.SetMoreTools([this](const AssistantConnection::Host& host) {
            return spark3d::ui::desktop::VaultTools([this]() { return workspace.findChild<PdmPage*>(); }, host.run);
        });
        ASSERT_TRUE(connection.Start(0));
    }
    /// Uses a tool as an AI program does, while the events of the window go on.
    QJsonObject Use(const char* tool, const QJsonObject& arguments = {}) {
        const QByteArray body = QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
                                                          {"params", QJsonObject{{"name", tool}, {"arguments", arguments}}}}).toJson(QJsonDocument::Compact);
        QTcpSocket socket;
        socket.connectToHost(QStringLiteral("127.0.0.1"), static_cast<quint16>(connection.Port()));
        socket.write("POST /mcp HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        EXPECT_TRUE(QTest::qWaitFor([&]() { return socket.state() == QAbstractSocket::UnconnectedState; }, 60000));
        const QByteArray reply = socket.readAll();
        const auto result = QJsonDocument::fromJson(reply.mid(reply.indexOf("\r\n\r\n") + 4)).object()[QStringLiteral("result")].toObject();
        const QString text = result[QStringLiteral("content")].toArray().last().toObject()[QStringLiteral("text")].toString();
        problem = result[QStringLiteral("isError")].toBool() ? text.toStdString() : std::string();
        return QJsonDocument::fromJson(text.toUtf8()).object();
    }
    AssistantConnection connection{session, []() { return QString(); }, nullptr};
    std::string problem; // Of the last tool, or empty
};

TEST_F(DesktopPdmAssistantTest, AnswersQuestionsAboutTheVault) {
    static_cast<void>(Use("vault_search"));
    EXPECT_NE(problem.find("not connected"), std::string::npos) << problem;
    Connect();
    AddPart(QStringLiteral("bracket"), false);
    const pdm::Vault::User ada{"ada", pdm::Role::Administrator};
    const auto id = vault->FilesAt({"bracket.SPARK"}).front().id;
    static_cast<void>(vault->AddNote(ada, id, 1, "Is it thick enough?", {}));

    EXPECT_EQ(Use("vault_search", {{"text", "brack"}, {"state", "In Work"}, {"type", "Part"}})["found"].toInt(), 1) << problem;
    EXPECT_EQ(Use("vault_search", {{"state", "Released"}})["found"].toInt(-1), 0) << problem;
    EXPECT_EQ(Use("vault_search", {{"folder", "Pumps"}})["found"].toInt(-1), 0) << problem;
    const auto about = Use("vault_file", {{"path", "bracket.SPARK"}});
    EXPECT_EQ(about["state"].toString(), QStringLiteral("In Work")) << problem;
    EXPECT_EQ(about["comments"].toArray().at(0).toObject()["text"].toString(), QStringLiteral("Is it thick enough?"));
    EXPECT_EQ(about["versions"].toArray().size(), 1);
    EXPECT_TRUE(Use("vault_parts_list", {{"path", "bracket.SPARK"}})["parts"].isArray()) << problem;
    EXPECT_TRUE(Use("vault_where_used", {{"path", "bracket.SPARK"}})["used_in"].toArray().isEmpty()) << problem;
    EXPECT_TRUE(Use("vault_changes")["change_orders"].isArray()) << problem;
    static_cast<void>(Use("vault_file", {{"path", "nothing.SPARK"}}));
    EXPECT_NE(problem.find("no file nothing.SPARK"), std::string::npos) << problem;

    EXPECT_TRUE(Use("vault_comment", {{"path", "bracket.SPARK"}, {"text", "5 mm would do"}})["written"].toBool()) << problem;
    EXPECT_EQ(vault->Notes({id}).size(), 2U);
    EXPECT_EQ(Use("vault_open", {{"path", "bracket.SPARK"}})["opening"].toString(), QStringLiteral("bracket.SPARK")) << problem;
    Settle();
    connection.SetReadOnly(true);
    static_cast<void>(Use("vault_comment", {{"path", "bracket.SPARK"}, {"text", "No"}}));
    EXPECT_FALSE(problem.empty()) << "only looking is allowed";
    EXPECT_EQ(vault->Notes({id}).size(), 2U);
}

} // namespace
