#pragma once

#include "pdm_list_dialog.hpp"
#include "pdm_rules.hpp"
#include "spark3d/services/pdm/vault_settings.hpp"

#include <memory>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QSpinBox;
class QTemporaryDir;

namespace spark3d::ui::desktop {

class PdmReleaseFiles;

/// The PDF, DXF and STEP files that were made when a file was released.
class PdmProductionDialog final : public PdmListDialog {
public:
    PdmProductionDialog(PdmSession& session, PdmReleaseFiles& maker, services::pdm::FileInfo file, bool mayMake, QWidget* parent);

private:
    struct Line {
        services::pdm::ReleaseFile file;
        int version = 0;
    };
    void AddFileButtons(QHBoxLayout& row);
    void Read(const QString& done);
    void Show(const services::pdm::FileDetails& details);
    [[nodiscard]] std::vector<Line> ChosenLines() const;
    void Open();
    void SaveAs();
    void SaveAll();
    /// Gets the files and puts them there, by their contents and places.
    void Save(const std::vector<std::pair<std::string, QString>>& files, const QString& done, std::function<void()> then = {});
    void MakeAgain();

    PdmReleaseFiles& maker_;
    services::pdm::FileInfo file_;
    bool mayMake_ = false;
    QString said_; // The last message about files being made
    services::pdm::DueRelease newest_; // The last released version. The version is 0 when there is none.
    std::vector<Line> lines_;
    std::shared_ptr<QTemporaryDir> opened_; // Other programs show the files in here.
    QTableWidget* table_ = nullptr;
    QLabel* about_ = nullptr;
};

/// What an administrator sets for everyone: part numbers, the files that a release makes, and the rules for reviews.
/// What the window needs to know about the vault besides its settings.
struct PdmVaultChoices {
    FolderChoices folders;
    QStringList makers; // Users who may release
    bool hasServer = true;
};

class PdmVaultSettingsDialog final : public PdmDialog {
public:
    PdmVaultSettingsDialog(const services::pdm::VaultSettings& settings, PdmVaultChoices choices, QWidget* parent);
    [[nodiscard]] services::pdm::VaultSettings Settings() const;

private:
    [[nodiscard]] QString Problem() const override;
    void ShowExample();

    services::pdm::VaultSettings settings_; // With what the other window sets

    QCheckBox* gives_ = nullptr;
    QLineEdit* pattern_ = nullptr;
    QSpinBox* next_ = nullptr;
    QLabel* example_ = nullptr;
    QCheckBox* pdf_ = nullptr;
    QCheckBox* dxf_ = nullptr;
    QCheckBox* step_ = nullptr;
    QComboBox* maker_ = nullptr;
    QCheckBox* secondPerson_ = nullptr;
    QCheckBox* notesDone_ = nullptr;
    QCheckBox* browser_ = nullptr;
};

} // namespace spark3d::ui::desktop
