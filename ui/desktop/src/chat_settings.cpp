#include "chat_settings.hpp"

#include "settings.hpp"
#include "spark3d/services/ai/chat_client.hpp"
#include "spark3d/services/cloud/storage_provider.hpp"
#include "theme.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <utility>

namespace spark3d::ui::desktop {

using services::ai::LlmConfig;
using services::ai::LlmProvider;

namespace {

constexpr const char* kStoreName = "SPARK3D AI Chat";

struct ProviderInfo {
    LlmProvider provider;
    const char* id; // In the settings and in the password store
    const char* name;
    const char* model;   // To start with. The list of the service has the others.
    const char* address; // Where a key comes from, or what has to be installed
    bool needsKey;
};

constexpr std::array kProviders{
    ProviderInfo{LlmProvider::Claude, "claude", QT_TRANSLATE_NOOP("ChatSettings", "Claude (Anthropic)"), "claude-opus-5-6", "https://platform.claude.com", true},
    ProviderInfo{LlmProvider::OpenAI, "openai", QT_TRANSLATE_NOOP("ChatSettings", "OpenAI, or a service like it"), "", "https://platform.openai.com", true},
    ProviderInfo{LlmProvider::Gemini, "gemini", QT_TRANSLATE_NOOP("ChatSettings", "Gemini (Google)"), "", "https://aistudio.google.com", true},
    ProviderInfo{LlmProvider::Ollama, "ollama", QT_TRANSLATE_NOOP("ChatSettings", "Ollama, on this computer"), "", "https://ollama.com", false},
    ProviderInfo{LlmProvider::LlamaCpp, "llamacpp", QT_TRANSLATE_NOOP("ChatSettings", "llama.cpp, on this computer"), "", "https://github.com/ggml-org/llama.cpp", false}};

const ProviderInfo& InfoOf(LlmProvider provider) {
    return *std::find_if(kProviders.begin(), kProviders.end(), [&](const auto& info) { return info.provider == provider; });
}

QString Setting(LlmProvider provider, const char* what) {
    return QStringLiteral("chat/%1/%2").arg(QLatin1String(InfoOf(provider).id), QLatin1String(what));
}

} // namespace

ChatSettings::ChatSettings(std::unique_ptr<services::cloud::ISecretStore> store) : store_(std::move(store)) {}
ChatSettings::~ChatSettings() = default;

LlmProvider ChatSettings::Provider() const {
    const QString id = Settings().value(QStringLiteral("chat/provider")).toString();
    const auto found = std::find_if(kProviders.begin(), kProviders.end(), [&](const auto& info) { return id == QLatin1String(info.id); });
    return found == kProviders.end() ? LlmProvider::Claude : found->provider;
}

void ChatSettings::SetProvider(LlmProvider provider) {
    Settings().setValue(QStringLiteral("chat/provider"), QLatin1String(InfoOf(provider).id));
}

LlmConfig ChatSettings::Config(LlmProvider provider) const {
    LlmConfig config;
    config.provider = provider;
    config.model = Settings().value(Setting(provider, "model"), QLatin1String(InfoOf(provider).model)).toString().toStdString();
    config.endpointUrl = Settings().value(Setting(provider, "address")).toString().toStdString();
    if (!keys_.contains(provider)) {
        std::string key;
        if (!NeedsKey(provider) || !store_->LoadSecret(kStoreName, InfoOf(provider).id, key).ok) {
            key.clear();
        }
        keys_[provider] = key;
    }
    config.apiKey = keys_[provider];
    return config;
}

void ChatSettings::SetModel(LlmProvider provider, const QString& model) {
    Settings().setValue(Setting(provider, "model"), model.trimmed());
}

void ChatSettings::SetAddress(LlmProvider provider, const QString& address) {
    if (address.trimmed().isEmpty()) {
        Settings().remove(Setting(provider, "address"));
    } else {
        Settings().setValue(Setting(provider, "address"), address.trimmed());
    }
}

bool ChatSettings::SetKey(LlmProvider provider, const QString& key) {
    const std::string typed = key.trimmed().toStdString();
    keys_[provider] = typed;
    if (typed.empty()) {
        static_cast<void>(store_->DeleteSecret(kStoreName, InfoOf(provider).id));
        return true;
    }
    return store_->StoreSecret(kStoreName, InfoOf(provider).id, typed).ok;
}

QString ChatSettings::Missing() const {
    const auto config = Config(Provider());
    if (NeedsKey(config.provider) && config.apiKey.empty() && config.endpointUrl.empty()) {
        return ChatSettingsDialog::tr("To start, choose an AI service and enter your key for it.");
    }
    if (config.model.empty() && config.provider != LlmProvider::LlamaCpp) {
        return ChatSettingsDialog::tr("To start, choose a model.");
    }
    return {};
}

QString ChatSettings::NameOf(LlmProvider provider) {
    return QCoreApplication::translate("ChatSettings", InfoOf(provider).name);
}

bool ChatSettings::NeedsKey(LlmProvider provider) {
    return InfoOf(provider).needsKey;
}

ChatSettingsDialog::ChatSettingsDialog(ChatSettings& settings, QWidget* parent) : QDialog(parent), settings_(settings) {
    setObjectName(QStringLiteral("chatSettings"));
    setWindowTitle(tr("AI Chat Settings"));
    setMinimumWidth(480);
    auto* layout = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("The chat sends what you write, and what it looks at in the open document, to the service that you choose here. "
                                "Services on the internet are paid with your own key. A model on this computer costs nothing and sends nothing away."),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* form = new QFormLayout;
    provider_ = new QComboBox(this);
    provider_->setObjectName(QStringLiteral("chatProvider"));
    for (const auto& info : kProviders) {
        provider_->addItem(ChatSettings::NameOf(info.provider), static_cast<int>(info.provider));
    }
    provider_->setCurrentIndex(provider_->findData(static_cast<int>(settings.Provider())));
    form->addRow(tr("Service"), provider_);
    key_ = new QLineEdit(this);
    key_->setObjectName(QStringLiteral("chatKey"));
    key_->setEchoMode(QLineEdit::Password);
    keyLabel_ = new QLabel(tr("Key"), this);
    form->addRow(keyLabel_, key_);
    auto* models = new QHBoxLayout;
    model_ = new QComboBox(this);
    model_->setObjectName(QStringLiteral("chatModel"));
    model_->setEditable(true);
    model_->setInsertPolicy(QComboBox::NoInsert);
    models->addWidget(model_, 1);
    auto* read = new QPushButton(tr("Read List"), this);
    read->setObjectName(QStringLiteral("chatReadModels"));
    read->setAutoDefault(false);
    read->setToolTip(tr("Asks the service for its models, which also shows whether the key is right"));
    models->addWidget(read);
    form->addRow(tr("Model"), models);
    address_ = new QLineEdit(this);
    address_->setObjectName(QStringLiteral("chatAddress"));
    address_->setToolTip(tr("Only for a service that is somewhere else"));
    form->addRow(tr("Address"), address_);
    layout->addLayout(form);

    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("chatSettingsMessage"));
    message_->setWordWrap(true);
    message_->setTextFormat(Qt::RichText);
    message_->setOpenExternalLinks(true);
    layout->addWidget(message_);
    layout->addStretch();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);

    connect(provider_, &QComboBox::currentIndexChanged, this, [this]() { ShowProvider(); });
    connect(read, &QPushButton::clicked, this, [this]() { ReadModels(); });
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() { Save(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    ShowProvider();
}

LlmProvider ChatSettingsDialog::Chosen() const {
    return static_cast<LlmProvider>(provider_->currentData().toInt());
}

LlmConfig ChatSettingsDialog::Typed() const {
    auto config = settings_.Config(Chosen());
    if (!key_->text().trimmed().isEmpty()) {
        config.apiKey = key_->text().trimmed().toStdString();
    }
    config.model = model_->currentText().trimmed().toStdString();
    config.endpointUrl = address_->text().trimmed().toStdString();
    return config;
}

void ChatSettingsDialog::ShowProvider() {
    const auto& info = InfoOf(Chosen());
    const auto config = settings_.Config(info.provider);
    key_->clear();
    key_->setPlaceholderText(config.apiKey.empty() ? QString() : tr("Saved. Type here only to change it"));
    key_->setVisible(info.needsKey);
    keyLabel_->setVisible(info.needsKey);
    model_->clear();
    model_->setEditText(QString::fromStdString(config.model));
    address_->setText(QString::fromStdString(config.endpointUrl));
    auto usual = config;
    usual.endpointUrl.clear();
    address_->setPlaceholderText(QString::fromStdString(services::ai::HttpLlmClient::ResolveEndpoint(usual)));
    Say((info.needsKey ? tr("You get a key at %1.") : tr("The program is at %1. Start it with a model that can use tools."))
                          .arg(QStringLiteral("<a href=\"%1\">%1</a>").arg(QLatin1String(info.address))));
}

void ChatSettingsDialog::Say(const QString& text, bool isError) {
    message_->setStyleSheet(isError ? QStringLiteral("color: %1;").arg(CurrentTheme().error.name()) : QString());
    message_->setText(text);
    adjustSize();
}

void ChatSettingsDialog::ReadModels() {
    Say(tr("Asking the service..."));
    auto* client = new services::ai::HttpChatClient(Typed(), this);
    client->ListModels([this, client, asked = Chosen()](const std::vector<std::string>& models, const std::string& error) {
        client->deleteLater();
        if (asked != Chosen()) {
            return;
        }
        if (!error.empty()) {
            Say(QString::fromStdString(error).toHtmlEscaped(), true);
            return;
        }
        const QString chosen = model_->currentText();
        model_->clear();
        for (const auto& model : models) {
            model_->addItem(QString::fromStdString(model));
        }
        model_->setEditText(chosen.isEmpty() ? model_->itemText(0) : chosen);
        Say(models.size() == 1 ? tr("The service answers. It has one model.") : tr("The service answers. It has %1 models.").arg(models.size()));
    });
}

void ChatSettingsDialog::Save() {
    const auto typed = Typed();
    if (const auto problem = services::ai::HttpChatClient::AddressProblem(typed); !problem.empty()) {
        Say(QString::fromStdString(problem).toHtmlEscaped(), true);
        return;
    }
    settings_.SetProvider(typed.provider);
    settings_.SetModel(typed.provider, QString::fromStdString(typed.model));
    settings_.SetAddress(typed.provider, address_->text());
    if (const QString key = key_->text(); !key.trimmed().isEmpty() && !settings_.SetKey(typed.provider, key)) {
        keyIsKept_ = false;
    }
    accept();
}

} // namespace spark3d::ui::desktop
