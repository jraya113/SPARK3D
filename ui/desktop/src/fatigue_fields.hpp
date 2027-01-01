#pragma once

#include "spark3d/simulation/fatigue_settings.hpp"

#include <QString>

class QComboBox;
class QDoubleSpinBox;
class QLineEdit;

namespace spark3d::ui::desktop {

class ParameterDialog;

/// The settings of a fatigue study, as fields of the panel for studies. It lives as long as the panel.
class FatigueFields {
public:
    FatigueFields(ParameterDialog& panel, const simulation::FatigueSettings& settings);

    /// Shows the fields that the choices need, or none.
    void Show(bool on);
    [[nodiscard]] simulation::FatigueSettings Read() const;
    /// What is wrong with the entries, or nothing.
    [[nodiscard]] QString Problem() const;

private:
    ParameterDialog& panel_;
    simulation::FatigueSettings before_;
    QComboBox* cycle_ = nullptr;
    QDoubleSpinBox* ratio_ = nullptr;
    QLineEdit* history_ = nullptr;
    QDoubleSpinBox* wanted_ = nullptr;
    QComboBox* finish_ = nullptr;
    QComboBox* mean_ = nullptr;
    QComboBox* survive_ = nullptr;
};

} // namespace spark3d::ui::desktop
