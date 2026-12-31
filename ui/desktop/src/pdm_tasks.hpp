#pragma once

#include "pdm_list_dialog.hpp"
#include "spark3d/services/pdm/reviews.hpp"

#include <QObject>

#include <optional>
#include <vector>

class QToolButton;

namespace spark3d::ui::desktop {

/// What waits for the user in the vault. Says so when something new comes, and shows on `button` how much there is.
class PdmTasks final : public QObject {
    Q_OBJECT

public:
    PdmTasks(PdmSession& session, QToolButton& button, QObject* parent);
    /// Asks the vault, after something changed there.
    void Look();
    void Clear(); // For another vault or user

signals:
    void Message(const QString& text);

private:
    void Show(const std::vector<services::pdm::Task>& tasks);

    PdmSession& session_;
    QToolButton& button_;
    std::optional<std::vector<services::pdm::Task>> known_; // Nothing before the first look
    int visit_ = 0;
};

/// The list of these. The user can choose one to go on with it.
class PdmTasksDialog final : public PdmListDialog {
    Q_OBJECT

public:
    PdmTasksDialog(PdmSession& session, QWidget* parent);
    [[nodiscard]] const std::optional<services::pdm::Task>& ToShow() const { return toShow_; }

private:
    void Show(const std::vector<services::pdm::Task>& tasks);
    void Take();

    std::vector<services::pdm::Task> tasks_;
    std::optional<services::pdm::Task> toShow_;
    QTableWidget* table_ = nullptr;
    QLabel* about_ = nullptr;
};

} // namespace spark3d::ui::desktop
