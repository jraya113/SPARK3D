// AI Chat in the window, with a model that says what the test has written down.
#include "desktop_test_fixture.hpp"

#include "chat_controller.hpp"
#include "chat_panel.hpp"
#include "chat_settings.hpp"
#include "spark3d/services/cloud/storage_provider.hpp"

#include <QDirIterator>
#include <QDockWidget>
#include <QPlainTextEdit>
#include <QTextBrowser>

#include <deque>
#include <map>
#include <utility>

namespace {

using namespace spark3d::services::ai;
using spark3d::ui::desktop::ChatController;
using spark3d::ui::desktop::ChatSettings;
using spark3d::ui::desktop::ChatSettingsDialog;

constexpr const char* kKey = "sk-test-5f0c";

class FakeStore final : public spark3d::services::cloud::ISecretStore {
public:
    explicit FakeStore(bool works = true) : works_(works) {}
    using Result = spark3d::services::cloud::StorageResult;
    Result StoreSecret(const std::string& service, const std::string& key, const std::string& value) override {
        if (works_) {
            kept_[service + key] = value;
        }
        return {works_, ""};
    }
    Result LoadSecret(const std::string& service, const std::string& key, std::string& out) override {
        const auto found = kept_.find(service + key);
        if (found == kept_.end()) {
            return {false, "none"};
        }
        out = found->second;
        return {true, ""};
    }
    Result DeleteSecret(const std::string& service, const std::string& key) override {
        kept_.erase(service + key);
        return {true, ""};
    }

private:
    std::map<std::string, std::string> kept_;
    bool works_;
};

/// What the model does, shared by the clients of a chat.
struct Script {
    std::deque<ChatReply> replies;
    std::vector<ChatRequest> requests;
    std::vector<LlmConfig> configs;
};

class ScriptedClient final : public QObject, public IChatClient {
public:
    explicit ScriptedClient(Script& script) : script_(script) {}
    void Send(const ChatRequest& request, ChatEvents events, std::function<void(ChatReply)> done) override {
        script_.requests.push_back(request);
        if (script_.replies.empty()) {
            return; // Thinks forever
        }
        QMetaObject::invokeMethod(this, [this, events = std::move(events), done = std::move(done)]() {
            auto reply = std::move(script_.replies.front());
            script_.replies.pop_front();
            if (!reply.turn.text.empty()) {
                events.text(reply.turn.text);
            }
            done(std::move(reply)); }, Qt::QueuedConnection);
    }
    void Cancel() override {}

private:
    Script& script_;
};

ChatReply Reply(const std::string& text, std::vector<ChatToolCall> calls = {}) {
    ChatReply reply;
    reply.end = calls.empty() ? ChatReply::End::Finished : ChatReply::End::WantsTools;
    reply.turn.role = ChatTurn::Role::Assistant;
    reply.turn.text = text;
    reply.turn.calls = std::move(calls);
    return reply;
}

class DesktopChatTest : public DesktopWorkspaceTest {
protected:
    void SetUp() override {
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, folder.path());
        chat = ChatController::Of(workspace);
        ASSERT_NE(chat, nullptr);
        chat->SetStore(std::make_unique<FakeStore>());
        chat->SetClientMaker([this](const LlmConfig& config) {
            script.configs.push_back(config);
            return std::make_unique<ScriptedClient>(script);
        });
        chat->Choices().SetKey(LlmProvider::Claude, QString::fromLatin1(kKey));
        Click(QStringLiteral("chatButton"));
    }
    void Ask(const QString& text) {
        workspace.findChild<QPlainTextEdit*>(QStringLiteral("chatInput"))->setPlainText(text);
        workspace.findChild<QToolButton*>(QStringLiteral("chatSend"))->click();
    }
    void AskAndWait(const QString& text) {
        Ask(text);
        ASSERT_TRUE(QTest::qWaitFor([this]() { return !chat->IsBusy(); }, 60000));
    }
    QStringList Lines(const char* name) const {
        QStringList texts;
        for (const auto* label : chat->Panel().findChildren<QLabel*>(QString::fromLatin1(name))) {
            texts << label->text();
        }
        return texts;
    }
    QTemporaryDir folder;
    Script script;
    ChatController* chat = nullptr;
};

} // namespace

TEST_F(DesktopChatTest, WhatItBuildsIsOneStepForUndo) {
    script.replies = {Reply("I start with a **plate**.", {{"1", "add_feature", R"({"type":"Box","dx":60,"dy":40,"dz":5})"}, {"2", "add_feature", R"({"type":"Cylinder","radius":4,"height":30})"}}),
                      Reply("Done. It is 60 mm wide.")};
    AskAndWait(QStringLiteral("Make a plate with a pin"));
    ASSERT_EQ(session.ListFeatures().size(), 2U);
    EXPECT_EQ(Lines("chatTool"), (QStringList{QStringLiteral("\u2713 Add feature"), QStringLiteral("\u2713 Add feature")}));
    const auto answers = chat->Panel().findChildren<QTextBrowser*>();
    ASSERT_EQ(answers.size(), 2);
    EXPECT_EQ(answers[0]->toPlainText(), QStringLiteral("I start with a plate."));
    auto* undo = chat->Panel().findChild<QToolButton*>(QStringLiteral("chatUndo"));
    ASSERT_NE(undo, nullptr);
    undo->click();
    EXPECT_TRUE(session.ListFeatures().empty()) << "one undo takes back all of it";
    ASSERT_TRUE(session.Redo().ok);
    EXPECT_EQ(session.ListFeatures().size(), 2U) << "and they are ordinary features";
}

TEST_F(DesktopChatTest, ItHasTheToolsOfAiPrograms) {
    script.replies = {Reply("Hello")};
    AskAndWait(QStringLiteral("Hi"));
    ASSERT_EQ(script.requests.size(), 1U);
    const auto& tools = script.requests[0].tools;
    const auto has = [&](const std::string& name) { return std::any_of(tools.begin(), tools.end(), [&](const auto& t) { return t.name == name; }); };
    EXPECT_TRUE(has("add_feature"));
    EXPECT_TRUE(has("look"));
    EXPECT_TRUE(has("save_document"));
    EXPECT_FALSE(has("begin_job")) << "the chat does that itself";
    EXPECT_NE(script.requests[0].system.find("list_feature_types"), std::string::npos);
}

TEST_F(DesktopChatTest, TheSelectionGoesAlong) {
    const auto body = AddBox(30, 20, 10);
    const auto face = session.ListFaces(body)[0].id;
    Select(face);
    script.replies = {Reply("It is flat.")};
    AskAndWait(QStringLiteral("What is this face?"));
    EXPECT_NE(script.requests[0].turns[0].text.find(face), std::string::npos);
}

TEST_F(DesktopChatTest, StopKeepsWhatIsBuilt) {
    script.replies = {Reply("", {{"1", "add_feature", R"({"type":"Box","dx":10,"dy":10,"dz":10})"}})};
    Ask(QStringLiteral("Make a tower"));
    ASSERT_TRUE(QTest::qWaitFor([this]() { return script.requests.size() == 2; }, 60000));
    EXPECT_TRUE(chat->IsBusy());
    workspace.findChild<QToolButton*>(QStringLiteral("chatSend"))->click(); // It says Stop now.
    EXPECT_FALSE(chat->IsBusy());
    EXPECT_EQ(session.ListFeatures().size(), 1U);
    script.replies = {Reply("", {{"2", "add_feature", R"({"type":"Box","dx":5,"dy":5,"dz":5})"}}), Reply("Done")};
    AskAndWait(QStringLiteral("Go on"));
    EXPECT_EQ(session.ListFeatures().size(), 2U) << "a new question can change the part again";
}

TEST_F(DesktopChatTest, ToolsThatFailAreShownAndTold) {
    script.replies = {Reply("", {{"1", "add_feature", R"({"type":"Nonsense"})"}, {"2", "add_feature", "{\"type\":"}}), Reply("That did not work.")};
    AskAndWait(QStringLiteral("Make it"));
    const auto& results = script.requests[1].turns.back().results;
    ASSERT_EQ(results.size(), 2U);
    EXPECT_FALSE(results[0].ok);
    EXPECT_NE(results[1].text.find("not valid JSON"), std::string::npos);
    EXPECT_TRUE(Lines("chatTool")[0].startsWith(QStringLiteral("\u2717")));
    EXPECT_EQ(chat->Panel().findChild<QToolButton*>(QStringLiteral("chatUndo")), nullptr);
}

TEST_F(DesktopChatTest, TheKeyIsInNoFile) {
    script.replies = {Reply("Hello")};
    AskAndWait(QStringLiteral("Hi"));
    ASSERT_EQ(script.configs.back().apiKey, kKey);
    chat->Choices().SetModel(LlmProvider::Claude, QStringLiteral("some-model"));
    int files = 0;
    for (QDirIterator it(folder.path(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); it.hasNext();) {
        QFile file(it.next());
        ASSERT_TRUE(file.open(QIODevice::ReadOnly));
        EXPECT_FALSE(file.readAll().contains(kKey)) << file.fileName().toStdString();
        ++files;
    }
    EXPECT_GT(files, 0);
}

TEST_F(DesktopChatTest, LongExamplesGoOnInTheNextLine) {
    // Colors come from the style sheet, so that they follow a change of the theme.
    for (const auto* label : chat->Panel().findChildren<QLabel*>()) {
        EXPECT_TRUE(label->styleSheet().isEmpty()) << label->objectName().toStdString();
    }
    const auto buttons = chat->Panel().findChildren<QToolButton*>();
    const auto wrapped = std::find_if(buttons.begin(), buttons.end(), [](const auto* each) { return each->hasHeightForWidth(); });
    ASSERT_NE(wrapped, buttons.end());
    EXPECT_GT((*wrapped)->heightForWidth(120), (*wrapped)->heightForWidth(2000));
}

TEST_F(DesktopChatTest, WithoutAPasswordStoreTheKeyIsKeptInMemory) {
    ChatSettings settings(std::make_unique<FakeStore>(false));
    EXPECT_FALSE(settings.Missing().isEmpty());
    EXPECT_FALSE(settings.SetKey(LlmProvider::Claude, QString::fromLatin1(kKey)));
    EXPECT_EQ(settings.Config(LlmProvider::Claude).apiKey, kKey);
    EXPECT_TRUE(settings.Missing().isEmpty());
}

TEST_F(DesktopChatTest, SettingsFollowTheService) {
    ChatSettingsDialog dialog(chat->Choices(), nullptr);
    auto* provider = dialog.findChild<QComboBox*>(QStringLiteral("chatProvider"));
    auto* key = dialog.findChild<QLineEdit*>(QStringLiteral("chatKey"));
    EXPECT_FALSE(key->isHidden());
    EXPECT_FALSE(key->text().contains(QLatin1String(kKey))) << "a saved key is never shown";
    provider->setCurrentIndex(provider->findData(static_cast<int>(LlmProvider::Ollama)));
    EXPECT_TRUE(key->isHidden());
    dialog.findChild<QComboBox*>(QStringLiteral("chatModel"))->setEditText(QStringLiteral("some-local-model"));
    dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    EXPECT_EQ(chat->Choices().Provider(), LlmProvider::Ollama);
    EXPECT_EQ(chat->Choices().Config(LlmProvider::Ollama).model, "some-local-model");
}
