#pragma once

#include "pdm_list_dialog.hpp"

#include <functional>
#include <optional>
#include <vector>

class QHBoxLayout;
class QTabWidget;

namespace spark3d::ui::desktop {

/// Asks what a change order is about.
class PdmOrderTextDialog final : public PdmDialog {
public:
    PdmOrderTextDialog(const QString& title, const QString& reason, bool isNew, QWidget* parent);
    [[nodiscard]] QString Title() const;
    [[nodiscard]] QString Reason() const;

private:
    [[nodiscard]] QString Problem() const override;

    QLineEdit* title_ = nullptr;
    QPlainTextEdit* reason_ = nullptr;
};

/// The change orders of the vault, with their files, what they affect and who did what.
class PdmOrdersDialog final : public PdmListDialog {
public:
    /// `selected` are the files that the user can add to an order.
    PdmOrdersDialog(PdmSession& session, services::pdm::Role role, std::vector<services::pdm::FileInfo> selected, QWidget* parent);

private:
    using Details = services::pdm::OrderDetails;
    struct Contents {
        std::vector<services::pdm::ChangeOrder> orders;
        std::optional<Details> shown;
    };
    void AddFileButtons();
    void AddStateButtons();
    /// Does the work, which returns the order to show, and reads the orders again.
    void Run(std::function<Id(PdmSession::Access&)> work, const QString& done);
    void AddSelected(services::pdm::OrderAction action);
    void Move(services::pdm::OrderState to, const QString& question);
    void Show(const Contents& contents);
    void ShowDetails();
    [[nodiscard]] bool IsShown(services::pdm::OrderState state) const;

    services::pdm::Role role_;
    std::vector<services::pdm::FileInfo> selected_;
    std::optional<Details> shown_;
    QTableWidget* orders_ = nullptr;
    QLabel* about_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QTableWidget* files_ = nullptr;
    QTableWidget* impact_ = nullptr;
    QTableWidget* record_ = nullptr;
};

} // namespace spark3d::ui::desktop
