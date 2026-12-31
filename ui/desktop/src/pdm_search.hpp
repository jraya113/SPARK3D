#pragma once

#include "pdm_dialogs.hpp"
#include "spark3d/services/pdm/file_search.hpp"

#include <QString>

#include <array>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace spark3d::ui::desktop {

/// The searches that the user saved for a vault. They stay on this computer.
[[nodiscard]] std::vector<services::pdm::FileSearch> SavedSearches(const std::string& vault);
void SaveSearches(const std::string& vault, const std::vector<services::pdm::FileSearch>& searches);

/// Asks what to look for in the whole vault: by words, type, state, person, time and properties.
class PdmSearchDialog final : public PdmDialog {
public:
    /// `files` are all in the vault, for the names to choose from and to say how many fit.
    PdmSearchDialog(std::string vault, std::vector<services::pdm::FileInfo> files, const services::pdm::FileSearch& last, QWidget* parent);
    [[nodiscard]] services::pdm::FileSearch Search() const;

private:
    struct Line { // Of a property
        QComboBox* name = nullptr;
        QComboBox* compare = nullptr;
        QLineEdit* value = nullptr;
    };
    void AddFields();
    void AddConditions();
    void AddSaving();
    void Show(const services::pdm::FileSearch& search);
    void ShowSaved(const std::string& chosen);
    void Update(); // How many files fit, and what the buttons can do
    void Save();
    void Delete();

    std::string vault_;
    std::vector<services::pdm::FileInfo> files_;
    std::vector<services::pdm::FileSearch> saved_;
    bool isShowing_ = false; // The fields change one after the other
    QComboBox* savedList_ = nullptr;
    QPushButton* delete_ = nullptr;
    QLineEdit* text_ = nullptr;
    QComboBox* type_ = nullptr;
    std::array<QCheckBox*, 4> states_{};
    QComboBox* role_ = nullptr;
    QComboBox* person_ = nullptr;
    QSpinBox* days_ = nullptr;
    std::array<Line, 3> conditions_{};
    QLineEdit* name_ = nullptr;
    QPushButton* save_ = nullptr;
    QLabel* count_ = nullptr;
};

} // namespace spark3d::ui::desktop
