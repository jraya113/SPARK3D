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

/// The panel for a new or changed study
class StudyQuestions {
public:
    StudyQuestions(Simulation& workspace, Simulation::Study& study, bool isNew) : workspace_(workspace), study_(study), isNew_(isNew) {}

    bool Run();

private:
    void BuildPanel();
    const StudyChoice& ChosenOne();
    void Update();
    void TakeAnswers();

    Simulation& workspace_;
    Simulation::Study& study_;
    bool isNew_;
    ParameterDialog panel_{isNew_ ? QObject::tr("New Study") : QObject::tr("Edit Study"), &workspace_.workspace_};
    PickField* pick_ = nullptr;
    QLineEdit* name_ = nullptr;
    QComboBox* kind_ = nullptr;
    QSpinBox* modes_ = nullptr;
    QCheckBox* large_ = nullptr;
    QCheckBox* yields_ = nullptr;
    ValueBox* lasts_ = nullptr;
    FatigueFields fatigue_{panel_, study_.fatigue};
    StudyWeldFields welds_{panel_, workspace_.workspace_.session_, study_.welds, isNew_};
    QLabel* note_ = nullptr;
    bool accepted_ = false;
};

bool StudyQuestions::Run() {
    BuildPanel();
    panel_.SetCheck([this, pick = pick_]() {
        const auto chosen = ChosenOne().kind;
        if (pick->items.size() > 1 && !simulation::TakesMoreParts(chosen)) {
            return QObject::tr("A study of the kind %1 is about one body. Select only one.").arg(QObject::tr(simulation::TitleOf(chosen)));
        }
        for (const auto& item : pick->items) {
            const auto shape = workspace_.workspace_.session_.GetBodyShape(item.bodyId);
            if (shape && kernel::IsMesh(shape.value)) {
                return QObject::tr("%1 is a mesh. Convert it to a solid first.").arg(workspace_.workspace_.NameOfPart(item.bodyId));
            }
        }
        return chosen == StudyKind::Fatigue ? fatigue_.Problem() : QString();
    });
    Update();
    accepted_ = panel_.Run();
    TakeAnswers();
    workspace_.EndPanel();
    return accepted_;
}

void StudyQuestions::BuildPanel() {
    PickField body;
    body.request = QObject::tr("Select the bodies to simulate");
    body.kinds = {SelectionKind::Body};
    body.many = body.manyBodies = true;
    const auto bodies = workspace_.workspace_.session_.ListBodies();
    const auto offer = [&](const std::string& id) {
        if (workspace_.workspace_.session_.GetBodyShape(id) && std::ranges::find(body.items, id, &SelectionInfo::bodyId) == body.items.end()) {
            body.items.push_back({SelectionKind::Body, id, {}, -1, id});
        }
    };
    for (const auto& id : simulation::BodiesOf(study_)) {
        offer(id);
    }
    if (body.items.empty()) {
        for (const auto& item : workspace_.workspace_.selectedItems_) {
            offer(item.bodyId);
        }
    }
    if (bodies.size() == 1) {
        offer(bodies.front().id);
    }
    pick_ = panel_.AddPickField(QStringLiteral("studyBody"), QObject::tr("Bodies:"), std::move(body));
    name_ = panel_.AddText(QStringLiteral("studyName"), QObject::tr("Name:"), Text(study_.name));
    QStringList kinds;
    for (const auto& entry : StudyChoices()) {
        kinds << entry.title;
    }
    kind_ = panel_.AddChoice(QStringLiteral("studyKind"), QObject::tr("Study:"), kinds);
    kind_->setCurrentIndex(ChoiceOf(study_.kind));
    modes_ = panel_.AddCount(QStringLiteral("studyModes"), QObject::tr("Shapes to find:"), study_.modes, 1, 50);
    large_ = panel_.AddCheck(QStringLiteral("largeMovement"), QObject::tr("Large movements"), study_.largeMovement);
    large_->setToolTip(QObject::tr("For thin parts that bend so far that the load acts on them in another way. Takes longer."));
    yields_ = panel_.AddCheck(QStringLiteral("yields"), QObject::tr("The material can bend for good"), study_.yields);
    yields_->setToolTip(QObject::tr(
        "Above its yield strength, the material gives way. The study also shows what stays after the load is gone. Takes longer."));
    lasts_ = panel_.AddNumber(QStringLiteral("impactMs"), QObject::tr("Follow it for:"), QObject::tr(" ms"), study_.impactMs, 0.0, 1000.0, 4);
    lasts_->setToolTip(QObject::tr("0 goes on until the parts are apart again."));
    note_ = panel_.AddNote(QStringLiteral("studyNote"));
    note_->setWordWrap(true);
    QObject::connect(kind_, &QComboBox::currentIndexChanged, &panel_, [this, yields = yields_]() {
        if (ChosenOne().bends) {
            yields->setChecked(true);
        }
    });
    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { Update(); });
    QObject::connect(&panel_, &ParameterDialog::FieldActivated, &workspace_,
                     [this]() { workspace_.workspace_.ShowPickField(*panel_.ActiveField()); });
}

const StudyChoice& StudyQuestions::ChosenOne() {
    return StudyChoices().at(static_cast<std::size_t>(std::max(0, kind_->currentIndex())));
}

void StudyQuestions::Update() {
    const auto& chosen = ChosenOne();
    panel_.SetShown(modes_, chosen.kind == StudyKind::Vibration || chosen.kind == StudyKind::Buckling);
    panel_.SetShown(large_, chosen.kind == StudyKind::Stress);
    panel_.SetShown(lasts_, chosen.kind == StudyKind::Impact);
    panel_.SetShown(yields_, chosen.kind == StudyKind::Stress);
    fatigue_.Show(chosen.kind == StudyKind::Fatigue);
    welds_.Show(pick_->Ids(SelectionKind::Body), chosen.kind);
    note_->setText(chosen.kind == StudyKind::Flow && !study_.rocketId.empty()
                       ? QObject::tr("How the air flows around the whole rocket. Select another body to study that one instead.")
                       : chosen.note);
}

void StudyQuestions::TakeAnswers() {
    if (accepted_) {
        const std::string bodyBefore = study_.bodyId;
        const auto before = simulation::BodiesOf(study_);
        // Faces belong to a body. The user picks them again on the ones that are new.
        simulation::SetBodies(study_, welds_.WithWelds(pick_->Ids(SelectionKind::Body), ChosenOne().kind));
        study_.welds = welds_.Read();
        const auto own = document::BodyMaterials(workspace_.workspace_.session_);
        const auto features = workspace_.workspace_.session_.ListFeatures();
        for (auto& part : study_.others) {
            if (std::ranges::find(before, part.bodyId) == before.end() && (own.contains(part.bodyId) || document::ComponentOfBody(features, part.bodyId).component)) {
                part.material = simulation::FromLibrary(workspace_.workspace_.MaterialOfBody(part.bodyId));
            }
        }
        if (study_.bodyId != bodyBefore) {
            study_.rocketId.clear();
        }
        ApplyChoice(study_, ChosenOne(), study_.kind);
        study_.impactMs = lasts_->value();
        study_.modes = modes_->value();
        study_.largeMovement = large_->isChecked();
        study_.yields = yields_->isChecked();
        if (study_.kind == StudyKind::Fatigue) {
            study_.fatigue = fatigue_.Read();
        }
        if (const auto text = name_->text().trimmed(); !text.isEmpty()) {
            study_.name = text.toStdString();
        }
    }
}

bool Simulation::StudyPanel(Study& study, bool isNew) {
    return StudyQuestions(*this, study, isNew).Run();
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
