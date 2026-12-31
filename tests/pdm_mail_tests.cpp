// E-mail notices of the Spark Vault server. All mail goes to a stand-in in this program.
#include "database.hpp"
#include "mail_notices.hpp"
#include "mail_stand_in.hpp"
#include "wire.hpp"

#include <gtest/gtest.h>

#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace spark3d::services::pdm;
using json = nlohmann::json;

namespace {

TEST(MailTest, AddressesArePlain) {
    for (const char* good : {"anna@example.com", "a.b+c@mail.example.com", "o'neil@example.com", "vault@localhost"}) {
        EXPECT_TRUE(IsMailAddress(good)) << good;
    }
    for (const char* bad : {"", "anna", "@example.com", "anna@", "a b@example.com", "a@b@c", "Anna <anna@example.com>", "a@example.com\r\nRCPT TO:<b@example.com>",
                            "a@example.com>", "ä@example.com", "a@.com", "a,b@example.com"}) {
        EXPECT_FALSE(IsMailAddress(bad)) << bad;
    }
}

TEST(MailTest, AHeadHasNoLinesOfTheText) {
    const auto text = Written({"anna@example.com", QStringLiteral("Größe\r\nBcc: ben@example.com ") + QString(60, QChar(0x20AC)), QStringLiteral(".\n")}, "vault@example.com");
    EXPECT_FALSE(text.contains("Bcc"));
    const auto subject = text.mid(text.indexOf("Subject: "));
    EXPECT_TRUE(subject.startsWith("Subject: =?UTF-8?B?"));
    for (const auto& line : text.split('\n')) {
        EXPECT_LE(line.size(), 100) << line.toStdString();
        EXPECT_NE(line, QByteArray(".\r"));
    }
}

class MailNoticesTest : public testing::Test {
protected:
    MailNoticesTest() {
        Vault::Create(Place(), "Workshop", "Admin", "long password");
        vault = std::make_unique<Vault>(Place());
        vault->AddUser(admin, {"Ada", Role::Approver, true}, "password of Ada");
        vault->AddUser(admin, {"Ed", Role::Editor, true}, "password of Ed");
        Start();
    }
    void Start() {
        notices.reset();
        notices = std::make_unique<MailNotices>(*vault, Place(), nullptr);
    }
    std::filesystem::path Place() const { return std::filesystem::path(folder.filePath(QStringLiteral("vault")).toStdU16String()); }
    json Ask(const Vault::User& user, const std::string& command, const json& request = json::object()) { return notices->Run(user, command, request).value(); }
    MailState Now() { return Ask(admin, "mail").get<MailState>(); }
    std::string Refused(const Vault::User& user, const std::string& command, const json& request = json::object()) {
        try {
            Ask(user, command, request);
        } catch (const VaultError& error) {
            return error.what();
        }
        return {};
    }
    MailAccount Account(const MailStandIn& server) const { return {true, "localhost", server.serverPort(), false, "vault", "secret", "vault@example.com", false}; }
    void SetAccount(const MailAccount& account) { Ask(admin, "set-mail-account", {{"account", account}}); }
    void SetAddress(const Vault::User& user, const std::string& address) { Ask(user, "set-mail-address", {{"address", address}}); }
    /// A file that waits for the approval of Ada.
    void SendToReview(const std::string& name) {
        const QByteArray text = QByteArray::fromStdString(name);
        const auto hash = QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex().toStdString();
        const auto upload = vault->IncomingFolder() / "upload";
        QFile file(QString::fromStdU16String(upload.u16string()));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly) && file.write(text) == text.size());
        file.close();
        vault->AcceptContent(upload, hash);
        const Id id = vault->CommitFiles(ed, {{{0, 0, name, hash, {}, {}}}, "First", false, "PC"}).front();
        vault->SetState(ed, {id}, State::InReview, "");
    }
    void Look() {
        notices->Look();
        ASSERT_TRUE(QTest::qWaitFor([this]() { return !Now().isSending; }, 10000));
    }

    QTemporaryDir folder;
    std::unique_ptr<Vault> vault;
    std::unique_ptr<MailNotices> notices;
    const Vault::User admin{"Admin", Role::Administrator};
    const Vault::User ada{"Ada", Role::Approver};
    const Vault::User ed{"Ed", Role::Editor};
};

TEST_F(MailNoticesTest, TellsOnceWhatIsNew) {
    MailStandIn server;
    SendToReview("old.spark3d");
    SetAccount(Account(server));
    SetAddress(ada, "ada@example.com");
    Look();
    EXPECT_TRUE(server.letters.empty()) << "It waited already.";

    SendToReview("Gehäuse.spark3d");
    Look();
    EXPECT_EQ(Now().problem, "");
    ASSERT_EQ(server.letters.size(), 1U);
    const auto letter = server.letters.front();
    EXPECT_EQ(letter.to, "ada@example.com");
    EXPECT_TRUE(letter.text.contains(QStringLiteral("Approve Gehäuse.spark3d\n  From Ed"))) << letter.text.toStdString();
    EXPECT_TRUE(letter.text.contains(QStringLiteral("\"Workshop\"")));
    EXPECT_FALSE(letter.text.contains(QStringLiteral("old.spark3d")));
    EXPECT_TRUE(letter.head.contains("Auto-Submitted: auto-generated"));
    EXPECT_EQ(server.signIn, " vault secret");
    EXPECT_FALSE(server.beforeEncryption.contains("AUTH") || server.beforeEncryption.contains("MAIL")) << server.beforeEncryption.toStdString();
    EXPECT_NE(Now().lastSent, 0);

    Look();
    Start(); // As after a restart of the server
    Look();
    EXPECT_EQ(server.letters.size(), 1U);

    SendToReview("a.spark3d");
    SendToReview("b.spark3d");
    Look();
    ASSERT_EQ(server.letters.size(), 2U);
    EXPECT_TRUE(server.letters.back().text.contains(QStringLiteral("a.spark3d")) && server.letters.back().text.contains(QStringLiteral("b.spark3d")));

    SetAddress(ada, "");
    SendToReview("c.spark3d");
    Look();
    EXPECT_EQ(server.letters.size(), 2U);
}

TEST_F(MailNoticesTest, SendsNothingUntilItIsTurnedOn) {
    MailStandIn server;
    SetAddress(ada, "ada@example.com");
    SendToReview("a.spark3d");
    Look();
    auto account = Account(server);
    account.isOn = false;
    SetAccount(account);
    Look();
    EXPECT_NE(Refused(admin, "test-mail"), "");
    EXPECT_TRUE(server.letters.empty());
}

TEST_F(MailNoticesTest, BriefMailNamesNothing) {
    MailStandIn server(true); // Encrypted from the start
    server.ways = "LOGIN";
    auto account = Account(server);
    account.isDirect = true;
    account.isBrief = true;
    SetAccount(account);
    SetAddress(ada, "ada@example.com");
    SendToReview("secret project.spark3d");
    Look();
    ASSERT_EQ(server.letters.size(), 1U) << Now().problem;
    EXPECT_FALSE(server.letters[0].text.contains(QStringLiteral("secret")) || server.letters[0].text.contains(QStringLiteral("Ed")) ||
                 server.letters[0].text.contains(QStringLiteral("Workshop")));
    EXPECT_EQ(server.signIn, "vault secret ");
}

TEST_F(MailNoticesTest, NeverSendsUnencrypted) {
    const auto expect = [this](MailStandIn& server, const char* problem) {
        SetAccount(Account(server));
        SetAddress(admin, "admin@example.com");
        Ask(admin, "test-mail");
        ASSERT_TRUE(QTest::qWaitFor([this]() { return !Now().isSending; }, 10000));
        EXPECT_NE(Now().problem.find(problem), std::string::npos) << Now().problem;
        EXPECT_TRUE(server.letters.empty());
        EXPECT_EQ(server.signIn, "");
        EXPECT_FALSE(server.beforeEncryption.contains("AUTH"));
    };
    {
        MailStandIn server;
        server.hasEncryption = false;
        expect(server, "offers no encryption");
    }
    {
        MailStandIn server;
        server.saysTooMuch = true;
        expect(server, "before the encryption began");
    }
    MailStandIn server;
    const auto trusting = QSslConfiguration::defaultConfiguration();
    auto careful = trusting;
    careful.setCaCertificates({});
    QSslConfiguration::setDefaultConfiguration(careful);
    Start(); // The certificate is one that nobody vouches for.
    expect(server, "certificate");
}

TEST_F(MailNoticesTest, SaysWhyAndTriesAgainLater) {
    MailStandIn server;
    server.refusesPassword = true;
    SetAccount(Account(server));
    SetAddress(ada, "ada@example.com");
    SetAddress(admin, "admin@example.com");
    SendToReview("a.spark3d");
    Look();
    EXPECT_NE(Now().problem.find("535 wrong"), std::string::npos) << Now().problem;
    EXPECT_EQ(Now().problem.find("secret"), std::string::npos);
    EXPECT_TRUE(notices->IsBehind());
    server.refusesPassword = false;
    server.signIn.clear();
    Look(); // Too early, or a wrong password would lock the account.
    EXPECT_EQ(server.signIn, "");
    Ask(admin, "test-mail"); // Ends the pause.
    ASSERT_TRUE(QTest::qWaitFor([this]() { return !Now().isSending; }, 10000));
    server.letters.clear();
    server.refusedAddress = "ada@example.com"; // Only hers. The administrator, who may approve too, still gets the mail.
    Look();
    ASSERT_EQ(server.letters.size(), 1U);
    EXPECT_EQ(server.letters[0].to, "admin@example.com");
    EXPECT_NE(Now().problem.find("ada@example.com"), std::string::npos) << Now().problem;
}

TEST_F(MailNoticesTest, KeepsThePasswordAndTheRights) {
    MailStandIn server;
    EXPECT_NE(Refused(ed, "set-mail-account", {{"account", Account(server)}}), "");
    EXPECT_NE(Refused(ed, "test-mail"), "");
    EXPECT_NE(Refused(ada, "set-mail-address", {{"address", "a@example.com\r\nDATA"}}), "");
    SetAccount(Account(server));
    SetAddress(ada, "ada@example.com");
    EXPECT_EQ(Ask(admin, "mail").dump().find("secret"), std::string::npos);
    EXPECT_TRUE(Now().hasPassword);
    const auto seen = Ask(ed, "mail").get<MailState>();
    EXPECT_TRUE(seen.isOn);
    EXPECT_EQ(seen.account, MailAccount{});
    EXPECT_FALSE(seen.hasPassword);
    EXPECT_EQ(seen.address, "") << "The address of someone else";

    auto changed = Account(server);
    changed.password.clear();
    changed.sender = "other@example.com";
    SetAccount(changed); // Keeps the password.
    EXPECT_TRUE(Now().hasPassword);
    changed.host = "elsewhere.example.com";
    EXPECT_NE(Refused(admin, "set-mail-account", {{"account", changed}}).find("password again"), std::string::npos);

    const auto file = QString::fromStdU16String((Place() / "mail.json").u16string());
    ASSERT_TRUE(QFile::exists(file));
#ifndef _WIN32
    EXPECT_EQ(QFile::permissions(file) & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther), QFile::Permissions());
#endif
    Database database((Place() / "vault.db").string());
    auto events = database.Query("SELECT detail FROM events WHERE action LIKE '%e-mail%'");
    ASSERT_TRUE(events.Next());
    EXPECT_EQ(events.Text(0), "From vault@example.com by localhost");
}

} // namespace
