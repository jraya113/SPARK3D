#pragma once

#include "spark3d/simulation/study.hpp"

#include <QString>

#include <vector>

namespace spark3d::ui::desktop {

/// One entry in the list of New Study. Some start a study of the same kind with other settings.
struct StudyChoice {
    simulation::StudyKind kind = simulation::StudyKind::Stress;
    QString title;
    QString note; // What the study answers
    bool bends = false;  // The material can yield
    bool touches = false; // Parts can slip and come apart
};

/// In the order of the list. The first one of each kind is the plain one.
[[nodiscard]] const std::vector<StudyChoice>& StudyChoices();
/// The entry that suits a study that is there.
[[nodiscard]] int ChoiceOf(simulation::StudyKind kind);
/// Gives a study that was just made or changed what this entry stands for. `before` is the kind that it had.
void ApplyChoice(simulation::Study& study, const StudyChoice& choice, simulation::StudyKind before);

} // namespace spark3d::ui::desktop
