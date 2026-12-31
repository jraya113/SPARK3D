#pragma once

#include "pdm_list_dialog.hpp"
#include "spark3d/services/pdm/mail.hpp"

class QSpinBox;

namespace spark3d::ui::desktop {

/// Where the user gets e-mail about what waits in the vault. Administrators also set here how the server sends it.
class PdmMailDialog final : public PdmListDialog {
    Q_OBJECT

public:
    PdmMailDialog(PdmSession& session, bool isAdministrator, QWidget* parent);

private:
    void AddAccount();
    void Show(const services::pdm::MailState& state);
    void ShowAccount();
    [[nodiscard]] services::pdm::MailAccount Entered() const;
    void SaveAddress();
    void SaveAccount();
    void Test();
    void AwaitTest(); // Asks the server until it knows how the test went

    services::pdm::MailState state_;
    bool isAdministrator_ = false;
    QLabel* about_ = nullptr;
    QLineEdit* address_ = nullptr;
    QCheckBox* isOn_ = nullptr;
    QLineEdit* host_ = nullptr;
    QComboBox* encryption_ = nullptr;
    QSpinBox* port_ = nullptr;
    QLineEdit* user_ = nullptr;
    QLineEdit* password_ = nullptr;
    QLineEdit* sender_ = nullptr;
    QCheckBox* isBrief_ = nullptr;
};

} // namespace spark3d::ui::desktop
