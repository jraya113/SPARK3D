// The Study Guide of the Simulate tab: what it shows, and the commands behind its steps.
#include "simulation.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/simulation/study_answers.hpp"
#include "study_guide.hpp"

#include <QToolButton>

namespace spark3d::ui::desktop {

using simulation::LoadKind;
using simulation::ResultState;
using simulation::StudyKind;
using simulation::StudyStepKind;

namespace {

/// The load that a study of this kind needs first.
LoadKind FirstLoad(StudyKind kind) {
    switch (kind) {
    case StudyKind::Heat: return LoadKind::Temperature;
    case StudyKind::Flow: return LoadKind::Wind;
    case StudyKind::Impact: return LoadKind::Speed;
    case StudyKind::Cooling: return LoadKind::HeatSource;
    default: return LoadKind::Force;
    }
}

} // namespace

void Simulation::BuildGuide(QToolButton& toggle) {
    guide_ = new StudyGuide(workspace_);
    toggle.setCheckable(true);
    toggle.setChecked(guide_->IsWanted());
    connect(&toggle, &QToolButton::toggled, guide_, &StudyGuide::SetWanted);
    connect(guide_, &StudyGuide::WantedChanged, &toggle, &QToolButton::setChecked);
    connect(guide_, &StudyGuide::StepPicked, this, [this](StudyStepKind step) {
        ParameterDialog::RunCommand(&workspace_, [this, step]() { FollowGuide(step); });
    });
}

void Simulation::UpdateGuide() {
    if (!guide_ || !open_) {
        return;
    }
    const auto* study = editor_.Get().Active();
    const auto* solved = CurrentResult();
    const bool old = solved && IsOutOfDate(study->id);
    guide_->Show(simulation::StepsOf(study, !solved ? ResultState::None : old ? ResultState::OutOfDate : ResultState::Current),
                 solved ? simulation::InWords(solved->result) : simulation::StudyAnswer{}, old);
}

void Simulation::FollowGuide(StudyStepKind step) {
    const auto* study = editor_.Get().Active();
    if (!study) {
        OnNewStudy();
        return;
    }
    switch (step) {
    case StudyStepKind::Study: OnEditStudy(); break;
    case StudyStepKind::Bodies: OnMaterial(simulation::BodyToGiveMaterial(*study)); break;
    case StudyStepKind::Printing: OnPrinting(); break;
    case StudyStepKind::Fluid: OnFluid(); break;
    case StudyStepKind::Contacts: OnContacts(); break;
    case StudyStepKind::Supports: OnSupport(simulation::SupportKind::Fixed); break;
    case StudyStepKind::Loads: OnLoad(FirstLoad(study->kind)); break;
    case StudyStepKind::Mesh: OnMeshSettings(); break;
    case StudyStepKind::Solve: OnSolve(); break;
    case StudyStepKind::Results: show_->setChecked(true); break;
    }
}

} // namespace spark3d::ui::desktop
