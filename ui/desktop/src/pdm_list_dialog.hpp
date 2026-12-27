#pragma once

#include "pdm_dialogs.hpp"

#include <QPointer>
#include <QString>

#include <functional>
#include <utility>
#include <vector>

class QHBoxLayout;

namespace spark3d::ui::desktop {

/// A window with lists from the vault. Its buttons do their work on the vault at once, and then it reads the lists again.
class PdmListDialog : public PdmDialog {
protected:
    using Id = services::pdm::Id;
    PdmListDialog(const char* name, const QString& title, PdmSession& session, QWidget* parent);

    [[nodiscard]] QTableWidget* AddTable(const char* name, const QStringList& columns);
    /// Adds a line that belongs to `id`.
    static void AddLine(QTableWidget& table, const QStringList& cells, Id id);
    /// Makes the columns as wide as their texts, but leaves the one that fills the rest as it is.
    static void FitColumns(QTableWidget& table);
    /// What the chosen lines belong to.
    [[nodiscard]] static std::vector<Id> Chosen(const QTableWidget& table);
    /// `can` says whether the button works now.
    void AddButton(QHBoxLayout& row, const char* name, const QString& text, std::function<bool()> can, std::function<void()> run);
    void AddState(const char* name); // The line that says what happened
    void UpdateButtons();
    void Say(const QString& text, bool problem);

    /// Does the work beside the window and hands what it returns to `show`, then says `done`.
    template <typename Contents>
    void Load(std::function<Contents(PdmSession::Access&)> work, std::function<void(const Contents&)> show, const QString& done) {
        SetBusy(true);
        const QPointer<PdmListDialog> self(this);
        session_.Run<Contents>(
            {}, std::move(work),
            [self, show = std::move(show), done](const Contents& contents) {
                if (self) {
                    self->SetBusy(false);
                    show(contents);
                    self->UpdateButtons();
                    self->Say(done, false);
                    self->MakeRoom();
                }
            },
            [self](const PdmSession::Problem& problem) {
                if (self) {
                    self->SetBusy(false);
                    self->Say(QString::fromUtf8(problem.what()), true);
                }
            });
    }

private:
    struct Button {
        QPushButton* button = nullptr;
        std::function<bool()> can;
    };
    void SetBusy(bool busy);

    PdmSession& session_;
    std::vector<QTableWidget*> tables_;
    std::vector<Button> buttons_;
    QLabel* state_ = nullptr;
    bool isBusy_ = false;
};

} // namespace spark3d::ui::desktop
