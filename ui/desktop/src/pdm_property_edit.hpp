#pragma once

#include "pdm_list_dialog.hpp"

#include <functional>
#include <map>
#include <string>
#include <vector>

class QComboBox;
class QLineEdit;
class QTableWidgetItem;

namespace spark3d::ui::desktop {

/// Edit Properties: a table with a line for each file and a column for each property, to change many files at once.
class PdmPropertyDialog final : public PdmListDialog {
public:
    using Changes = std::map<Id, services::pdm::Properties>;
    /// `save` stores the changes in the vault and waits. Gives what went wrong, or nothing.
    using Store = std::function<QString(const Changes&, const std::string& comment)>;
    PdmPropertyDialog(PdmSession& session, const std::vector<Id>& files, Store save, QWidget* parent);
    ~PdmPropertyDialog() override;

    /// Closing also comes from Esc and from Android's back button, so it asks before texts get lost.
    void reject() override;

private:
    void AddFill();
    void StartTyping(QTableWidgetItem& item);
    [[nodiscard]] bool IsTyping() const;
    void Show(const std::vector<services::pdm::Workspace::PropertyFile>& files);
    int ColumnFor(const QString& property); // Adds it if it is new
    void AddCell(int row, int column);
    void Edited(QTableWidgetItem& item);
    void Fill();
    void SaveAll();
    [[nodiscard]] Changes Changed() const;

    Store store_;
    std::vector<services::pdm::Workspace::PropertyFile> found_; // By line
    QTableWidget* files_ = nullptr;
    QComboBox* property_ = nullptr;
    QLineEdit* value_ = nullptr;
    QLineEdit* comment_ = nullptr;
};

} // namespace spark3d::ui::desktop
