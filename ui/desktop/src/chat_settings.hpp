#pragma once

#include "spark3d/services/ai/llm_client.hpp"

#include <QDialog>
#include <QString>

#include <map>
#include <memory>

class QComboBox;
class QLabel;
class QLineEdit;

namespace spark3d::services::cloud {
class ISecretStore;
}

namespace spark3d::ui::desktop {

/// Which AI service the chat uses. The settings file has everything except the keys. Those are in the password
/// store of the system, or only in memory when there is none.
class ChatSettings {
public:
    explicit ChatSettings(std::unique_ptr<services::cloud::ISecretStore> store);
    ~ChatSettings();

    [[nodiscard]] services::ai::LlmProvider Provider() const;
    void SetProvider(services::ai::LlmProvider provider);
    /// The chosen model and address, with the key.
    [[nodiscard]] services::ai::LlmConfig Config(services::ai::LlmProvider provider) const;
    void SetModel(services::ai::LlmProvider provider, const QString& model);
    void SetAddress(services::ai::LlmProvider provider, const QString& address);
    /// False when the key is only kept until SPARK3D closes. An empty key removes it.
    bool SetKey(services::ai::LlmProvider provider, const QString& key);

    /// Why nothing can be asked yet, or an empty text.
    [[nodiscard]] QString Missing() const;
    [[nodiscard]] static QString NameOf(services::ai::LlmProvider provider);
    [[nodiscard]] static bool NeedsKey(services::ai::LlmProvider provider);

private:
    std::unique_ptr<services::cloud::ISecretStore> store_;
    mutable std::map<services::ai::LlmProvider, std::string> keys_; // What was read from the store or typed
};

/// The window for them.
class ChatSettingsDialog final : public QDialog {
    Q_OBJECT

public:
    ChatSettingsDialog(ChatSettings& settings, QWidget* parent);
    /// False when this computer has no password store, so that the key is gone when SPARK3D closes.
    [[nodiscard]] bool IsKeyKept() const { return keyIsKept_; }

private:
    [[nodiscard]] services::ai::LlmProvider Chosen() const;
    /// What is typed now, also before it is saved
    [[nodiscard]] services::ai::LlmConfig Typed() const;
    void ShowProvider();
    void Say(const QString& text, bool isError = false);
    void ReadModels();
    void Save();

    ChatSettings& settings_;
    QComboBox* provider_ = nullptr;
    QLineEdit* key_ = nullptr;
    QLabel* keyLabel_ = nullptr;
    QComboBox* model_ = nullptr;
    QLineEdit* address_ = nullptr;
    QLabel* message_ = nullptr;
    bool keyIsKept_ = true;
};

} // namespace spark3d::ui::desktop
