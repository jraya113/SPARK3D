#include "study_choices.hpp"

#include "simulation_names.hpp"

#include <QCoreApplication>

#include <algorithm>

namespace spark3d::ui::desktop {

using simulation::StudyKind;

namespace {

constexpr double kDryMetal = 0.15; // A usual friction between machined parts

QString Tr(const char* text) { return QCoreApplication::translate("spark3d::ui::desktop::Simulation", text); }

StudyChoice Plain(StudyKind kind, const char* note) { return {kind, Tr(simulation::TitleOf(kind)), Tr(note)}; }

} // namespace

const std::vector<StudyChoice>& StudyChoices() {
    static const std::vector<StudyChoice> choices{
        Plain(StudyKind::Stress, "Does it hold? How the body bends under loads, and where the stress is highest."),
        Plain(StudyKind::Vibration, "Does it shake? The frequencies at which the body starts to shake by itself."),
        Plain(StudyKind::Buckling, "Does it buckle? How much larger the loads may get before a slender body gives way."),
        Plain(StudyKind::Heat, "How hot does it get? How warm each place gets when temperatures no longer change."),
        Plain(StudyKind::HeatStress, "Does heat harm it? The temperatures, and the stress that they and the loads cause."),
        Plain(StudyKind::Flow, "How does air or water move? How a gas or a liquid flows around the body, or through its holes."),
        Plain(StudyKind::Warping, "Does the print warp? How a 3D printed part bends when its layers cool."),
        Plain(StudyKind::Impact, "Does it survive a fall? What happens when the bodies fall on a floor or hit each other. A time of 0 follows them until they are apart again."),
        Plain(StudyKind::Cooling, "Does it stay cool? How hot parts get in still air, wind or the air of a fan. Select the board, its components and the case."),
        Plain(StudyKind::Fatigue, "How many times can it take it? How often the loads can come and go before a crack starts."),
        {StudyKind::Stress, Tr("Permanent bending"), Tr("Does it stay bent? What gives way under the load, and how much bend is left after the load is gone. This is a stress study in which the material can bend for good."), true, false},
        {StudyKind::Stress, Tr("Contact and bolts"), Tr("Do parts slip or come apart? How parts press on each other, rub and open. Tighten bolts with Bolt Preload. This is a stress study in which parts only touch."), false, true}};
    return choices;
}

int ChoiceOf(StudyKind kind) {
    const auto& all = StudyChoices();
    return static_cast<int>(std::ranges::find(all, kind, &StudyChoice::kind) - all.begin());
}

void ApplyChoice(simulation::Study& study, const StudyChoice& choice, StudyKind before) {
    study.kind = choice.kind;
    if (choice.kind != StudyKind::Flow) {
        study.rocketId.clear();
    }
    if (choice.kind == StudyKind::Impact && before != choice.kind && study.contacts.empty()) {
        study.contact = simulation::ContactKind::Touching; // Else a part would stick to what it hits.
        study.friction = std::max(study.friction, 0.2);
    }
    if (choice.kind == StudyKind::Warping && !study.printing.on) {
        study.printing.on = true;
        UseCommonHeat(study);
    }
    if (choice.touches) {
        study.contact = simulation::ContactKind::Touching;
        study.friction = study.friction > 0.0 ? study.friction : kDryMetal;
    }
}

} // namespace spark3d::ui::desktop
