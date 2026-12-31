#pragma once

#include "pdm_list_dialog.hpp"
#include "spark3d/services/pdm/vault_settings.hpp"

#include <QString>

#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

/// Folders of the vault with their paths
using FolderChoices = std::vector<std::pair<services::pdm::Id, QString>>;

/// What each user may do in one folder. A choice counts at once.
class PdmFolderRightsDialog final : public PdmListDialog {
public:
    PdmFolderRightsDialog(PdmSession& session, Id folder, const QString& path, QWidget* parent);

private:
    struct Contents {
        std::vector<services::pdm::UserInfo> users;
        std::vector<services::pdm::FolderRight> rights;
    };
    void Read(const std::vector<services::pdm::FolderRight>* wanted, const QString& done);
    void Show(const Contents& contents);
    void AddUser(const std::string& user, const QString& name);
    void Change(const std::string& user, int role);

    Id folder_ = 0;
    std::vector<services::pdm::FolderRight> rights_;
    QTableWidget* table_ = nullptr;
};

/// Asks for one of the states that the vault has besides the usual ones.
class PdmStageDialog final : public PdmDialog {
public:
    PdmStageDialog(const std::vector<services::pdm::Stage>& stages, const QString& files, QWidget* parent);
    /// Empty for only the usual state
    [[nodiscard]] std::string Stage() const;
    [[nodiscard]] std::string Comment() const;

private:
    QComboBox* stage_ = nullptr;
    QPlainTextEdit* comment_ = nullptr;
};

/// The part of the settings with patterns for some files and states with own names.
class PdmVaultRulesDialog final : public PdmDialog {
public:
    PdmVaultRulesDialog(const services::pdm::VaultSettings& settings, FolderChoices folders, QWidget* parent);
    [[nodiscard]] services::pdm::VaultSettings Settings() const;

private:
    [[nodiscard]] QString Problem() const override;
    QTableWidget* MakeTable(const char* name, const QStringList& columns, std::function<void()> add);
    void AddPattern(const services::pdm::NumberRule& rule);
    void AddStage(const services::pdm::Stage& stage);

    services::pdm::VaultSettings settings_;
    FolderChoices folders_;
    QTableWidget* patterns_ = nullptr;
    QTableWidget* stages_ = nullptr;
};

} // namespace spark3d::ui::desktop
