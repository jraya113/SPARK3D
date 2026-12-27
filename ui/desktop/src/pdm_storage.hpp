#pragma once

#include "pdm_dialogs.hpp"

#include <QList>

#include <functional>

class QHBoxLayout;
class QPushButton;

namespace spark3d::ui::desktop {

/// Whether the files in the vault are all there and undamaged, and what can be done when they are not.
class PdmStorageDialog final : public PdmDialog {
public:
    PdmStorageDialog(PdmSession& session, bool isCloud, QWidget* parent);

private:
    using Report = services::pdm::StorageReport;
    [[nodiscard]] QPushButton* AddButton(QHBoxLayout& row, const char* name, const QString& text, std::function<void()> run);
    /// Runs the work, which ends with a new report, and then says `done`.
    void Run(const QString& doing, std::function<Report(PdmSession::Access&)> work, std::function<QString()> done);
    void Repair(const QString& backup);
    void Show(const Report& report);
    void Say(const QString& text, bool problem);

    PdmSession& session_;
    Report report_;
    QLabel* summary_ = nullptr;
    QTableWidget* problems_ = nullptr;
    QLabel* state_ = nullptr;
    QList<QPushButton*> buttons_;
    QPushButton* repair_ = nullptr;
    QPushButton* fromBackup_ = nullptr; // Only for a server
    QPushButton* cleanUp_ = nullptr;
};

} // namespace spark3d::ui::desktop
