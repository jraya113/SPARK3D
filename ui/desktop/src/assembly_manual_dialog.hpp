#pragma once

#include "spark3d/presentation/assembly_manual.hpp"

#include <QDialog>
#include <QString>

#include <cstddef>
#include <map>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace spark3d::ui::desktop {

/// The steps of an assembly manual, to put them in another order, and how its pages look. The look is remembered.
class AssemblyManualDialog final : public QDialog {
    Q_OBJECT

public:
    /// `planned` is what Suggest Again goes back to.
    AssemblyManualDialog(const presentation::ManualModel& model, std::vector<presentation::ManualStep> steps,
                         std::vector<presentation::ManualStep> planned, QWidget* parent);

    [[nodiscard]] const std::vector<presentation::ManualStep>& Steps() const { return steps_; }
    /// Without the side that the pictures look from.
    [[nodiscard]] presentation::ManualLayout Layout() const;

private:
    [[nodiscard]] QLayout* MakeStepButtons();
    [[nodiscard]] QLayout* MakeLook();
    void Accept();
    /// Shows the steps again, with this one selected.
    void ShowSteps(int selected);
    void ShowSelected();
    void Rename(const QString& title);
    void Move(int by);
    void JoinWithPrevious();
    /// Each kind of part gets a step of its own.
    void Split();
    [[nodiscard]] int Selected() const;
    /// "2x Screw, Lid"
    [[nodiscard]] QString PartsOf(const presentation::ManualStep& step) const;
    [[nodiscard]] QString RowText(std::size_t step) const;
    /// The bodies of a step by the place of their part in the parts list.
    [[nodiscard]] std::map<std::size_t, std::vector<std::string>> ByPart(const presentation::ManualStep& step) const;

    std::vector<presentation::ManualStep> steps_;
    std::vector<presentation::ManualStep> planned_;
    std::vector<QString> names_;                  // Of the parts
    std::map<std::string, std::size_t> partOf_;   // By body
    QListWidget* list_ = nullptr;
    QLineEdit* title_ = nullptr;
    QPushButton* up_ = nullptr;
    QPushButton* down_ = nullptr;
    QPushButton* join_ = nullptr;
    QPushButton* split_ = nullptr;
    QComboBox* paper_ = nullptr;
    QComboBox* perPage_ = nullptr;
    QCheckBox* partsPage_ = nullptr;
    QCheckBox* finished_ = nullptr;
    QCheckBox* shaded_ = nullptr;
};

} // namespace spark3d::ui::desktop
