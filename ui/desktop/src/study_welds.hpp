#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/simulation/results.hpp"
#include "spark3d/simulation/run_study.hpp"

#include <QString>

#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QWidget;

namespace spark3d::ui::desktop {

class ParameterDialog;

/// Which welds a study takes and how it checks them, as fields of the panel for studies. It lives as long as the panel.
class StudyWeldFields {
public:
    StudyWeldFields(ParameterDialog& panel, const document::ICommandSession& session, const simulation::WeldCheck& check, bool isNew);

    /// Shows the fields that suit these bodies and this kind of study, or none.
    void Show(const std::vector<std::string>& bodyIds, simulation::StudyKind kind);
    /// The bodies with the welds between them, when the user wants those.
    [[nodiscard]] std::vector<std::string> WithWelds(std::vector<std::string> bodyIds, simulation::StudyKind kind) const;
    [[nodiscard]] simulation::WeldCheck Read() const;

private:
    [[nodiscard]] std::vector<std::string> Missing(const std::vector<std::string>& bodyIds, simulation::StudyKind kind) const;

    ParameterDialog& panel_;
    const document::ICommandSession& session_;
    QCheckBox* take_ = nullptr;
    QComboBox* code_ = nullptr;
    QDoubleSpinBox* filler_ = nullptr;
    QCheckBox* across_ = nullptr;
};

/// How a study without settings of its own checks welds: AISC for documents in inches, and the filler as the welds say.
[[nodiscard]] simulation::WeldCheck UsualWeldCheck(const document::ICommandSession& session, bool inInches);

/// The welds among the bodies of the study, for solving it.
[[nodiscard]] std::vector<simulation::WeldedJoint> WeldsOfStudy(const document::ICommandSession& session, const simulation::Study& study);

/// A window with the force and the strength of each weld.
void ShowWeldStrength(QWidget& parent, const simulation::StudyResult& result, document::LengthUnit unit);

} // namespace spark3d::ui::desktop
