// The studies of the document: starting, changing, copying and deleting them.
#include "fatigue_fields.hpp"
#include "material_catalog.hpp"
#include "parameter_dialog.hpp"
#include "simulation.hpp"
#include "simulation_names.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "study_choices.hpp"
#include "study_welds.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

using simulation::StudyKind;
using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

/// What to do next in a study that was just started.
QString StartedMessage(const simulation::Study& study) {
    const QString name = Text(study.name);
    const QString material = Text(study.material.name);
    switch (study.kind) {
    case StudyKind::Flow: return Simulation::tr("Started %1 with %2. Add a wind, or a speed, volume or pressure at each hole, then press Simulate.").arg(name, Text(study.fluid.name));
    case StudyKind::Warping: return Simulation::tr("Started %1. Choose the plastic with Study Material and the temperatures with 3D Printing, then press Simulate.").arg(name);
    case StudyKind::Impact: return Simulation::tr("Started %1 with the material %2. Press Impact to say how fast it moves and what it hits, then press Simulate.").arg(name, material);
    case StudyKind::Cooling:
        return Simulation::tr("Started %1. Double-click the parts below it to choose their materials, say which ones make heat with Heat Source, add a wind or a fan if there is one, then press Simulate.").arg(name);
    case StudyKind::Fatigue: return Simulation::tr("Started %1 with the material %2. Add supports and the largest loads that come and go, then press Simulate.").arg(name, material);
    default: return Simulation::tr("Started %1 with the material %2. Add supports and loads, then press Simulate.").arg(name, material);
    }
}

} // namespace

bool Simulation::StudyPanel(Study& study, bool isNew) {
    ParameterDialog panel(isNew ? tr("New Study") : tr("Edit Study"), &workspace_);
    PickField body;
    body.request = tr("Select the bodies to simulate");
    body.kinds = {SelectionKind::Body};
    body.many = body.manyBodies = true;
    const auto bodies = workspace_.session_.ListBodies();
    const auto offer = [&](const std::string& id) {
        if (workspace_.session_.GetBodyShape(id) && std::ranges::find(body.items, id, &SelectionInfo::bodyId) == body.items.end()) {
            body.items.push_back({SelectionKind::Body, id, {}, -1, id});
        }
    };
    for (const auto& id : simulation::BodiesOf(study)) {
        offer(id);
    }
    if (body.items.empty()) {
        for (const auto& item : workspace_.selectedItems_) {
            offer(item.bodyId);
        }
    }
    if (bodies.size() == 1) {
        offer(bodies.front().id);
    }
    auto* pick = panel.AddPickField(QStringLiteral("studyBody"), tr("Bodies:"), std::move(body));
    auto* name = panel.AddText(QStringLiteral("studyName"), tr("Name:"), Text(study.name));
    QStringList kinds;
    for (const auto& entry : StudyChoices()) {
        kinds << entry.title;
    }
    auto* kind = panel.AddChoice(QStringLiteral("studyKind"), tr("Study:"), kinds);
    kind->setCurrentIndex(ChoiceOf(study.kind));
    const auto chosenOne = [kind]() -> const StudyChoice& { return StudyChoices().at(static_cast<std::size_t>(std::max(0, kind->currentIndex()))); };
    auto* modes = panel.AddCount(QStringLiteral("studyModes"), tr("Shapes to find:"), study.modes, 1, 50);
    auto* large = panel.AddCheck(QStringLiteral("largeMovement"), tr("Large movements"), study.largeMovement);
    large->setToolTip(tr("For thin parts that bend so far that the load acts on them in another way. Takes longer."));
    auto* yields = panel.AddCheck(QStringLiteral("yields"), tr("The material can bend for good"), study.yields);
    yields->setToolTip(tr("Above its yield strength, the material gives way. The study also shows what stays after the load is gone. Takes longer."));
    auto* lasts = panel.AddNumber(QStringLiteral("impactMs"), tr("Follow it for:"), tr(" ms"), study.impactMs, 0.0, 1000.0, 4);
    lasts->setToolTip(tr("0 goes on until the parts are apart again."));
    FatigueFields fatigue(panel, study.fatigue);
    StudyWeldFields welds(panel, workspace_.session_, study.welds, isNew);
    auto* note = panel.AddNote(QStringLiteral("studyNote"));
    note->setWordWrap(true);
    connect(kind, &QComboBox::currentIndexChanged, &panel, [chosenOne, yields]() {
        if (chosenOne().bends) {
            yields->setChecked(true);
        }
    });
    const auto update = [&]() {
        const auto& chosen = chosenOne();
        panel.SetShown(modes, chosen.kind == StudyKind::Vibration || chosen.kind == StudyKind::Buckling);
        panel.SetShown(large, chosen.kind == StudyKind::Stress);
        panel.SetShown(lasts, chosen.kind == StudyKind::Impact);
        panel.SetShown(yields, chosen.kind == StudyKind::Stress);
        fatigue.Show(chosen.kind == StudyKind::Fatigue);
        welds.Show(pick->Ids(SelectionKind::Body), chosen.kind);
        note->setText(chosen.kind == StudyKind::Flow && !study.rocketId.empty() ? tr("How the air flows around the whole rocket. Select another body to study that one instead.") : chosen.note);
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, update);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
    panel.SetCheck([this, pick, chosenOne, &fatigue]() {
        const auto chosen = chosenOne().kind;
        if (pick->items.size() > 1 && !simulation::TakesMoreParts(chosen)) {
            return tr("A study of the kind %1 is about one body. Select only one.").arg(tr(simulation::TitleOf(chosen)));
        }
        for (const auto& item : pick->items) {
            const auto shape = workspace_.session_.GetBodyShape(item.bodyId);
            if (shape && kernel::IsMesh(shape.value)) {
                return tr("%1 is a mesh. Convert it to a solid first.").arg(workspace_.NameOfPart(item.bodyId));
            }
        }
        return chosen == StudyKind::Fatigue ? fatigue.Problem() : QString();
    });
    update();
    const bool accepted = panel.Run();
    if (accepted) {
        const std::string bodyBefore = study.bodyId;
        const auto before = simulation::BodiesOf(study);
        // Faces belong to a body. The user picks them again on the ones that are new.
        simulation::SetBodies(study, welds.WithWelds(pick->Ids(SelectionKind::Body), chosenOne().kind));
        study.welds = welds.Read();
        const auto own = document::BodyMaterials(workspace_.session_);
        const auto features = workspace_.session_.ListFeatures();
        for (auto& part : study.others) {
            if (std::ranges::find(before, part.bodyId) == before.end() && (own.contains(part.bodyId) || document::ComponentOfBody(features, part.bodyId).component)) {
                part.material = simulation::FromLibrary(workspace_.MaterialOfBody(part.bodyId));
            }
        }
        if (study.bodyId != bodyBefore) {
            study.rocketId.clear();
        }
        ApplyChoice(study, chosenOne(), study.kind);
        study.impactMs = lasts->value();
        study.modes = modes->value();
        study.largeMovement = large->isChecked();
        study.yields = yields->isChecked();
        if (study.kind == StudyKind::Fatigue) {
            study.fatigue = fatigue.Read();
        }
        if (const auto text = name->text().trimmed(); !text.isEmpty()) {
            study.name = text.toStdString();
        }
    }
    EndPanel();
    return accepted;
}

void Simulation::OnNewStudy() {
    if (!workspace_.RequireBodies()) {
        return;
    }
    const auto& book = editor_.Get();
    Study study;
    study.id = book.nextId;
    study.name = FreshName(book.studies, "Study");
    // Generic stands for a material that nobody chose yet. It has no stiffness.
    const auto* steel = materials::Find("Steel, Mild");
    const bool chosen = workspace_.activeMaterialName_ != QLatin1String("Generic");
    study.material = simulation::FromLibrary(steel && !chosen ? *steel : workspace_.activeMaterial_);
    study.welds = UsualWeldCheck(workspace_.session_, workspace_.Unit() == document::LengthUnit::Inch);
    if (StudyPanel(study, true)) {
        if (const auto own = document::BodyMaterials(workspace_.session_); own.contains(study.bodyId)) {
            study.material = simulation::FromLibrary(workspace_.MaterialOfBody(study.bodyId));
        }
        const QString message = StartedMessage(study);
        const int next = study.id + 1;
        Store(std::move(study), next, message);
    }
}

void Simulation::OnEditStudy() {
    const auto* active = editor_.Get().Active();
    if (!active) {
        workspace_.Refuse(tr("There is no study yet. Start one with New Study."));
        return;
    }
    Study study = *active;
    if (StudyPanel(study, false)) {
        Store(std::move(study), 0, tr("Changed the study."));
    }
}

void Simulation::OnCopyStudy() {
    const auto* active = editor_.Get().Active();
    if (!active) {
        workspace_.Refuse(tr("There is no study yet. Start one with New Study."));
        return;
    }
    const auto& book = editor_.Get();
    Study copy = *active;
    copy.id = book.nextId;
    copy.name = FreshName(book.studies, "Study");
    const QString message = tr("Copied %1 to %2.").arg(Text(active->name), Text(copy.name));
    const int next = copy.id + 1;
    Store(std::move(copy), next, message);
}

void Simulation::OnDeleteStudy(int id) {
    auto book = editor_.Get();
    const auto it = std::find_if(book.studies.begin(), book.studies.end(), [id](const Study& s) { return s.id == id; });
    if (it == book.studies.end()) {
        workspace_.Refuse(tr("There is no study to delete."));
        return;
    }
    const QString name = Text(it->name);
    book.studies.erase(it);
    if (book.active == id) {
        book.active = book.studies.empty() ? 0 : book.studies.front().id;
    }
    editor_.Set(std::move(book));
    Changed();
    emit workspace_.StatusMessage(tr("Deleted %1. Undo brings it back.").arg(name));
}

} // namespace spark3d::ui::desktop
