#pragma once

#include "spark3d/simulation/study.hpp"

#include <string>
#include <vector>

namespace spark3d::simulation {

/// What a study needs, one after the other, for the list that guides the user.
enum class StudyStepKind { Study, Bodies, Printing, Fluid, Contacts, Supports, Loads, Mesh, Solve, Results };

struct StudyStep {
    StudyStepKind kind = StudyStepKind::Study;
    std::string text; // What is there, or what to do
    bool done = false;
    bool optional = false; // The study can be solved without it
};

/// What is known about the results of the study.
enum class ResultState { None, OutOfDate, Current };

/// The first step that is not done and not optional is the next one to do. Without a study, only the first step.
[[nodiscard]] std::vector<StudyStep> StepsOf(const Study* study, ResultState results);

/// The first body without a known material, in the order of BodiesOf. 0 when all have one.
[[nodiscard]] int BodyToGiveMaterial(const Study& study);

} // namespace spark3d::simulation
