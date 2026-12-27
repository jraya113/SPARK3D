#pragma once

#include "pdm_dialogs.hpp"

#include <QList>

#include <vector>

class QComboBox;
class QPushButton;

namespace spark3d::ui::desktop {

/// The link that opens a shared view in a web browser.
[[nodiscard]] QString LinkOf(const PdmSession::Login& login, const services::pdm::SharedView& view);

/// The name of an open document, with the branch when its file is the copy of one. `root` is the folder of the vault's copies.
[[nodiscard]] QString NameWithBranch(const QString& root, const QString& file, const QString& name);

/// Asks for the name of a view and how long it is shared.
class PdmShareDialog final : public PdmDialog {
public:
    PdmShareDialog(const QString& name, bool onlyHere, QWidget* parent);
    [[nodiscard]] QString Name() const;
    /// 0 keeps it until someone deletes it.
    [[nodiscard]] int Days() const;

private:
    [[nodiscard]] QString Problem() const override;

    QLineEdit* name_ = nullptr;
    QComboBox* days_ = nullptr;
};

/// The views that are shared now, and the ended ones that the user may delete, with their links and what people wrote about them.
class PdmViewsDialog final : public PdmDialog {
public:
    /// `select` is the view to start with.
    PdmViewsDialog(PdmSession& session, const PdmSession::Login& login, services::pdm::Id select, QWidget* parent);

private:
    void Load();
    void Show(const std::vector<services::pdm::SharedView>& views);
    void ShowComments();
    void Send(std::function<void(PdmSession::Access&)> work, const QString& done);
    void Say(const QString& text, bool problem);
    [[nodiscard]] const services::pdm::SharedView* Selected() const;

    PdmSession& session_;
    PdmSession::Login login_;
    services::pdm::Id select_ = 0;
    std::vector<services::pdm::SharedView> views_;
    QTableWidget* table_ = nullptr;
    QTableWidget* comments_ = nullptr;
    QLineEdit* link_ = nullptr;
    QList<QPushButton*> linkButtons_; // Of no use for a view that has ended
    QLabel* state_ = nullptr;
};

} // namespace spark3d::ui::desktop
