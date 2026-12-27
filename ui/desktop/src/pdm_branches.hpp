#pragma once

#include "pdm_list_dialog.hpp"
#include "spark3d/services/pdm/branches.hpp"

#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace spark3d::ui::desktop {

/// The branches of the vault: how their files differ from the main version, and what becomes of them.
class PdmBranchesDialog final : public PdmListDialog {
public:
    /// `selected` are the files that a branch can get.
    PdmBranchesDialog(PdmSession& session, bool mayEdit, std::vector<services::pdm::FileInfo> selected, QWidget* parent);
    /// The folder of the branch that the user wants to work in, or 0.
    [[nodiscard]] services::pdm::Id FolderToShow() const { return folderToShow_; }

private:
    using Branch = services::pdm::Branch;
    using BranchFile = services::pdm::BranchFile;
    struct Contents {
        std::vector<Branch> branches;
        std::optional<Branch> shown;
        std::vector<BranchFile> files;
    };
    void AddButtons();
    /// Does the work, which returns the branch to show, and reads the branches again.
    void Run(std::function<Id(PdmSession::Access&)> work, const QString& done);
    void Start();
    [[nodiscard]] std::vector<Id> SelectedIds() const;
    void TakeOver();
    void Drop();
    void Choose(bool take);
    void Show(const Contents& contents);
    void ShowFiles();
    [[nodiscard]] bool IsOpen() const;
    [[nodiscard]] static bool NeedsChoice(const BranchFile& file);
    [[nodiscard]] QString ResultOf(const BranchFile& file) const;

    bool mayEdit_ = false;
    std::vector<services::pdm::FileInfo> selected_;
    std::optional<Branch> shown_;
    std::vector<BranchFile> contents_;
    std::map<Id, bool> choices_; // True for the file of the branch
    Id folderToShow_ = 0;
    QTableWidget* branches_ = nullptr;
    QLabel* about_ = nullptr;
    QTableWidget* files_ = nullptr;
};

} // namespace spark3d::ui::desktop
