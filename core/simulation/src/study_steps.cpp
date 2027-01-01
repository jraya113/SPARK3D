#include "spark3d/simulation/study_steps.hpp"

#include <algorithm>

namespace spark3d::simulation {

namespace {

std::string Counted(std::size_t count, const char* one, const char* many) {
    return std::to_string(count) + ' ' + (count == 1 ? one : many);
}

/// Whether the values that the study needs of its materials are there. The rest of the study is taken as done.
bool MaterialsAreKnown(const Study& study) {
    Study filled = study;
    if (filled.supports.empty() || std::ranges::none_of(filled.supports, [&](const Support& s) { return Accepts(study.kind, s.kind); })) {
        filled.supports.push_back({});
    }
    const auto missing = MissingInput(filled);
    return missing.find("is not known") == std::string::npos && missing.find("Poisson") == std::string::npos;
}

StudyStep MaterialStep(const Study& study) {
    if (study.kind == StudyKind::Flow) {
        return {StudyStepKind::Fluid, "The fluid is " + study.fluid.name, study.fluid.densityKgM3 > 0.0, false};
    }
    const auto count = BodiesOf(study).size();
    if (!MaterialsAreKnown(study)) {
        return {StudyStepKind::Bodies, "Choose a material whose values are known", false, false};
    }
    return {StudyStepKind::Bodies, count == 1 ? "The part is made of " + study.material.name : Counted(count, "part has its material", "parts have their materials"), true, false};
}

StudyStep SupportStep(const Study& study) {
    const auto count = static_cast<std::size_t>(std::ranges::count_if(study.supports, [&](const Support& s) { return Accepts(study.kind, s.kind); }));
    const bool optional = study.kind == StudyKind::Vibration || study.kind == StudyKind::Impact;
    if (count == 0) {
        return {StudyStepKind::Supports, optional ? "Say where the part is held, if it is" : "Say where the part is held", false, optional};
    }
    return {StudyStepKind::Supports, Counted(count, "support holds the part", "supports hold the part"), true, optional};
}

StudyStep LoadStep(const Study& study) {
    const auto count = static_cast<std::size_t>(std::ranges::count_if(study.loads, [&](const Load& l) { return Accepts(study.kind, l.kind); }));
    if (count > 0) {
        return {StudyStepKind::Loads, Counted(count, "load is on the part", "loads are on the part"), true, false};
    }
    switch (study.kind) {
    case StudyKind::Heat: return {StudyStepKind::Loads, "Say where heat comes in and where it goes", false, false};
    case StudyKind::Flow: return {StudyStepKind::Loads, "Say what moves the fluid", false, false};
    case StudyKind::Impact: return {StudyStepKind::Loads, "Say how fast the part hits something", false, false};
    case StudyKind::Cooling: return {StudyStepKind::Loads, "Say which parts make heat", false, false};
    default: return {StudyStepKind::Loads, "Say what pushes or pulls on the part", false, false};
    }
}

} // namespace

int BodyToGiveMaterial(const Study& study) {
    const auto count = BodiesOf(study).size();
    for (std::size_t i = 0; i < count; ++i) {
        Study alone = study;
        alone.others.clear();
        alone.contacts.clear();
        alone.material = MaterialOf(study, i);
        if (!MaterialsAreKnown(alone)) {
            return static_cast<int>(i);
        }
    }
    return 0;
}

std::vector<StudyStep> StepsOf(const Study* study, ResultState results) {
    std::vector<StudyStep> steps;
    if (!study) {
        steps.push_back({StudyStepKind::Study, "Start a study: choose what you want to know", false, false});
        return steps;
    }
    steps.push_back({StudyStepKind::Study, std::string("The study is about: ") + TitleOf(study->kind), true, false});
    steps.push_back(MaterialStep(*study));
    if (study->kind == StudyKind::Warping) {
        steps.push_back({StudyStepKind::Printing, study->printing.on ? "The printing is set up" : "Say how the part is printed", study->printing.on, false});
    }
    if (!study->others.empty() && study->kind != StudyKind::Cooling && TakesMoreParts(study->kind)) {
        steps.push_back({StudyStepKind::Contacts, std::string("Where parts touch: ") + TitleOf(study->contact), true, true});
    }
    if (Accepts(study->kind, SupportKind::Fixed)) {
        steps.push_back(SupportStep(*study));
    }
    if (study->kind != StudyKind::Vibration && study->kind != StudyKind::Warping) {
        steps.push_back(LoadStep(*study));
    }
    const bool sized = study->elementSize > 0.0 || !study->localSizes.empty();
    steps.push_back({StudyStepKind::Mesh, sized ? "You chose the size of the elements" : "The size of the elements is found for you", true, true});
    const bool current = results == ResultState::Current;
    const auto missing = MissingInput(*study);
    steps.push_back({StudyStepKind::Solve, current                              ? "The study is solved"
                                           : results == ResultState::OutOfDate ? "Something has changed. Press Simulate again"
                                                                               : "Press Simulate",
                     current, false});
    if (!current && !missing.empty() && std::ranges::none_of(steps, [](const StudyStep& s) { return !s.done && !s.optional && s.kind != StudyStepKind::Solve; })) {
        steps.back().text = missing; // Such as a load history that is still empty
    }
    if (current) {
        steps.push_back({StudyStepKind::Results, "Look at the results, or save a report", true, true});
    }
    return steps;
}

} // namespace spark3d::simulation
