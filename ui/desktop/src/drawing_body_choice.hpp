#pragma once

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QString>

#include <string>
#include <vector>

class QComboBox;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace spark3d::ui::desktop {

class ParameterDialog;

/// The fields of a view's panel that say which bodies of the model it shows, see drawing::View::bodies.
/// They are hidden for a model of one body. The panel must outlive it.
class BodyChoice {
public:
    using Bodies = std::vector<DesktopWorkspace::DrawnBody>;

    BodyChoice(ParameterDialog& panel, const Bodies& bodies, const std::vector<std::string>& chosen);
    BodyChoice(const BodyChoice&) = delete;
    BodyChoice& operator=(const BodyChoice&) = delete;

    /// For another model.
    void SetBodies(const Bodies& bodies, const std::vector<std::string>& chosen);
    /// Empty for all of them.
    [[nodiscard]] std::vector<std::string> Chosen() const;
    /// The user wants only some, and has not said which.
    [[nodiscard]] bool IsMissing() const;
    [[nodiscard]] static QString Help();

private:
    [[nodiscard]] bool IsLimited() const;
    void Filter();
    void CheckListed(bool on);
    void Show();

    ParameterDialog& panel_;
    QComboBox* which_ = nullptr;
    QLineEdit* find_ = nullptr;
    QListWidget* list_ = nullptr;
    QPushButton* check_ = nullptr;
    QPushButton* uncheck_ = nullptr;
    std::vector<std::string> gone_; // Chosen before, and not in the model now. An undo can bring them back.
};

} // namespace spark3d::ui::desktop
