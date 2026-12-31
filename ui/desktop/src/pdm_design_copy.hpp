#pragma once

#include "pdm_list_dialog.hpp"
#include "spark3d/services/pdm/design_copy.hpp"

#include <map>
#include <string>
#include <vector>

class QLineEdit;
class QTableWidgetItem;

namespace spark3d::ui::desktop {

/// Copies whole designs: which of their files become new ones, and how those are called.
class PdmDesignCopyDialog final : public PdmListDialog {
public:
    PdmDesignCopyDialog(PdmSession& session, const std::vector<services::pdm::FileInfo>& selected, QWidget* parent);
    /// The place of the first copy in the vault. Empty when nothing was copied.
    [[nodiscard]] const std::string& Copied() const { return copied_; }

private:
    void AddFields(const services::pdm::FileInfo& first);
    void Edited(QTableWidgetItem& item);
    /// Gives the copies their names again, and shows them.
    void Update();
    void Copy();

    services::pdm::Design design_;
    std::map<Id, std::string> ownPaths_; // That the user typed for single files
    std::string copied_;
    QLineEdit* folder_ = nullptr;
    QLineEdit* find_ = nullptr;
    QLineEdit* replace_ = nullptr;
    QLineEdit* comment_ = nullptr;
    QTableWidget* files_ = nullptr;
};

} // namespace spark3d::ui::desktop
