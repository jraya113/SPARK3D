// The studies of the document: starting, changing, copying and deleting them.
#include "material_catalog.hpp"
#include "parameter_dialog.hpp"
#include "simulation.hpp"
#include "simulation_names.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>

#include <algorithm>
#include <array>
#include <utility>

namespace spark3d::ui::desktop {

using simulation::StudyKind;
using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

constexpr std::array kStudyKinds{StudyKind::Stress, StudyKind::Vibration,  StudyKind::Buckling,
                                 StudyKind::Heat,   StudyKind::HeatStress, StudyKind::Flow,
                                 StudyKind::Warping, StudyKind::Impact,    StudyKind::Cooling};

QString Text(const std::string& text) {
    return QString::fromStdString(text);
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
    for (const auto kind : kStudyKinds) {
        kinds << tr(simulation::TitleOf(kind));
    }
    auto* kind = panel.AddChoice(QStringLiteral("studyKind"), tr("Study:"), kinds);
    kind->setCurrentIndex(static_cast<int>(std::find(kStudyKinds.begin(), kStudyKinds.end(), study.kind) - kStudyKinds.begin()));
    auto* modes = panel.AddCount(QStringLiteral("studyModes"), tr("Shapes to find:"), study.modes, 1, 50);
    auto* large = panel.AddCheck(QStringLiteral("largeMovement"), tr("Large movements"), study.largeMovement);
    large->setToolTip(tr("For thin parts that bend so far that the load acts on them in another way. Takes longer."));
    auto* yields = panel.AddCheck(QStringLiteral("yields"), tr("The material can bend for good"), study.yields);
    yields->setToolTip(tr("Above its yield strength, the material gives way. The study also shows what stays after the load is gone. Takes longer."));
    auto* lasts = panel.AddNumber(QStringLiteral("impactMs"), tr("Follow it for:"), tr(" ms"), study.impactMs, 0.0, 1000.0, 4);
    lasts->setToolTip(tr("0 goes on until the parts are apart again."));
    auto* note = panel.AddNote(QStringLiteral("studyNote"));
    note->setWordWrap(true);
    const auto update = [&]() {
        const auto chosen = kStudyKinds.at(static_cast<std::size_t>(kind->currentIndex()));
        panel.SetShown(modes, chosen == StudyKind::Vibration || chosen == StudyKind::Buckling);
        panel.SetShown(large, chosen == StudyKind::Stress);
        panel.SetShown(lasts, chosen == StudyKind::Impact);
        panel.SetShown(yields, chosen == StudyKind::Stress);
        switch (chosen) {
        case StudyKind::Stress: note->setText(tr("How the body bends under loads, and where the stress is highest.")); break;
        case StudyKind::Vibration: note->setText(tr("The frequencies at which the body starts to shake by itself.")); break;
        case StudyKind::Buckling: note->setText(tr("How much larger the loads may get before a slender body gives way.")); break;
        case StudyKind::Heat: note->setText(tr("How warm each place gets when temperatures no longer change.")); break;
        case StudyKind::HeatStress: note->setText(tr("The temperatures, and the stress that they and the loads cause.")); break;
        case StudyKind::Flow:
            note->setText(study.rocketId.empty() ? tr("How a gas or a liquid flows around the body, or through its holes.")
                                                 : tr("How the air flows around the whole rocket. Select another body to study that one instead."));
            break;
        case StudyKind::Warping: note->setText(tr("How a 3D printed part bends when its layers cool.")); break;
        case StudyKind::Impact: note->setText(tr("What happens when the bodies fall on a floor or hit each other. A time of 0 follows them until they are apart again.")); break;
        case StudyKind::Cooling: note->setText(tr("How hot parts get in still air, wind or the air of a fan. Select the board, its components and the case.")); break;
        }
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, update);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
    panel.SetCheck([this, pick, kind]() {
        const auto chosen = kStudyKinds.at(static_cast<std::size_t>(kind->currentIndex()));
        if (pick->items.size() > 1 && !simulation::TakesMoreParts(chosen)) {
            return tr("A study of the kind %1 is about one body. Select only one.").arg(tr(simulation::TitleOf(chosen)));
        }
        for (const auto& item : pick->items) {
            const auto shape = workspace_.session_.GetBodyShape(item.bodyId);
            if (shape && kernel::IsMesh(shape.value)) {
                return tr("%1 is a mesh. Convert it to a solid first.").arg(workspace_.NameOfPart(item.bodyId));
            }
        }
        return QString();
    });
    update();
    const bool accepted = panel.Run();
    if (accepted) {
        const std::string bodyBefore = study.bodyId;
        const auto before = simulation::BodiesOf(study);
        // Faces belong to a body. The user picks them again on the ones that are new.
        simulation::SetBodies(study, pick->Ids(SelectionKind::Body));
        const auto own = document::BodyMaterials(workspace_.session_);
        const auto features = workspace_.session_.ListFeatures();
        for (auto& part : study.others) {
            if (std::ranges::find(before, part.bodyId) == before.end() && (own.contains(part.bodyId) || document::ComponentOfBody(features, part.bodyId).component)) {
                part.material = simulation::FromLibrary(workspace_.MaterialOfBody(part.bodyId));
            }
        }
        const auto chosen = kStudyKinds.at(static_cast<std::size_t>(kind->currentIndex()));
        if (study.bodyId != bodyBefore || chosen != StudyKind::Flow) {
            study.rocketId.clear();
        }
        if (chosen == StudyKind::Impact && study.kind != chosen && study.contacts.empty()) {
            study.contact = simulation::ContactKind::Touching; // Else a part would stick to what it hits.
            study.friction = std::max(study.friction, 0.2);
        }
        study.kind = chosen;
        study.impactMs = lasts->value();
        study.modes = modes->value();
        study.largeMovement = large->isChecked();
        study.yields = yields->isChecked();
        if (study.kind == StudyKind::Warping && !study.printing.on) {
            study.printing.on = true;
            UseCommonHeat(study);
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
    if (StudyPanel(study, true)) {
        if (const auto own = document::BodyMaterials(workspace_.session_); own.contains(study.bodyId)) {
            study.material = simulation::FromLibrary(workspace_.MaterialOfBody(study.bodyId));
        }
        const QString message = tr("Started %1 with the material %2. Add supports and loads, then press Simulate.")
                                    .arg(Text(study.name), Text(study.material.name));
        const QString flowMessage = tr("Started %1 with %2. Add a wind, or a speed, volume or pressure at each hole, then press Simulate.")
                                        .arg(Text(study.name), Text(study.fluid.name));
        const QString warpMessage = tr("Started %1. Choose the plastic with Study Material and the temperatures with 3D Printing, then press Simulate.")
                                        .arg(Text(study.name));
        const QString impactMessage = tr("Started %1 with the material %2. Press Impact to say how fast it moves and what it hits, then press Simulate.")
                                          .arg(Text(study.name), Text(study.material.name));
        const QString coolMessage = tr("Started %1. Double-click the parts below it to choose their materials, say which ones make heat with Heat Source, add a wind or a fan if there is one, then press Simulate.").arg(Text(study.name));
        const auto kind = study.kind;
        const int next = study.id + 1;
        Store(std::move(study), next, kind == StudyKind::Flow ? flowMessage : kind == StudyKind::Warping ? warpMessage : kind == StudyKind::Impact ? impactMessage : kind == StudyKind::Cooling ? coolMessage : message);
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
