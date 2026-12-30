#include "material_catalog.hpp"
#include "parameter_dialog.hpp"
#include "simulation.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::Vec3;
using simulation::InfillPattern;
using simulation::LoadDirection;
using simulation::LoadKind;
using simulation::StudyKind;
using simulation::SupportKind;
using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

/// The values of a material that the user can type.
struct OpenValues {
    bool young = false;
    bool poisson = false;
    bool density = false;
    bool yield = false;
    bool conductivity = false;
    bool expansion = false;
    bool breakStrength = false;
    bool breakStretch = false;
};

OpenValues MissingValues(const materials::Material& known) {
    const auto values = simulation::FromLibrary(known);
    return {!known.youngsModulus, !known.poissonRatio, false, values.yieldMPa == 0.0,
            !known.conductivity,  !known.expansion,    values.breakMPa == 0.0, values.breakStretch == 0.0};
}

/// True for this material of the library, also when the user typed the values that it lacks.
bool IsFrom(const simulation::Material& used, const materials::Material& known) {
    auto expected = simulation::FromLibrary(known);
    const auto missing = MissingValues(known);
    const auto allow = [](bool typed, double& value, double have) { value = typed ? have : value; };
    allow(missing.young, expected.youngMPa, used.youngMPa);
    allow(missing.poisson, expected.poisson, used.poisson);
    allow(missing.yield, expected.yieldMPa, used.yieldMPa);
    allow(missing.conductivity, expected.conductivityWmK, used.conductivityWmK);
    allow(missing.expansion, expected.expansionPerK, used.expansionPerK);
    // Studies that were saved by an earlier version have no values for the moment when it breaks.
    allow(missing.breakStrength || used.breakMPa == 0.0, expected.breakMPa, used.breakMPa);
    allow(missing.breakStretch || used.breakStretch == 0.0, expected.breakStretch, used.breakStretch);
    return expected == used;
}

constexpr double kLargest = 1.0e9;
constexpr std::array kStudyKinds{StudyKind::Stress, StudyKind::Vibration,  StudyKind::Buckling,
                                 StudyKind::Heat,   StudyKind::HeatStress, StudyKind::Flow,
                                 StudyKind::Warping, StudyKind::Impact,    StudyKind::Cooling};
constexpr std::array kInfillPatterns{InfillPattern::Grid,  InfillPattern::Lines,  InfillPattern::Triangles,
                                     InfillPattern::Cubic, InfillPattern::Gyroid, InfillPattern::Honeycomb};
constexpr std::array<Vec3, 6> kAxes{Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, -1, 0}, Vec3{0, 0, 1}, Vec3{0, 0, -1}};

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

/// "Force 2" when the study has a "Force 1" already.
template <typename Items>
std::string FreshName(const Items& items, const std::string& title) {
    for (int number = 1;; ++number) {
        std::string name = title + " " + std::to_string(number);
        if (std::none_of(items.begin(), items.end(), [&](const auto& item) { return item.name == name; })) {
            return name;
        }
    }
}

struct Preset {
    double value;
    double largest;
    int decimals;
};

Preset PresetOf(LoadKind kind) {
    switch (kind) {
    case LoadKind::Force:
    case LoadKind::Bearing: return {100.0, kLargest, 3};
    case LoadKind::Pressure: return {1.0, 1.0e6, 6};
    case LoadKind::Moment: return {10.0, kLargest, 4};
    case LoadKind::Gravity: return {9.81, 1.0e6, 4};
    case LoadKind::Spin: return {1000.0, 1.0e7, 2};
    case LoadKind::Warming: return {50.0, 5000.0, 2};
    case LoadKind::Temperature: return {100.0, 5000.0, 2};
    case LoadKind::HeatFlow:
    case LoadKind::HeatSource: return {10.0, kLargest, 4};
    case LoadKind::HeatSpot: return {0.5, kLargest, 5};
    case LoadKind::Convection: return {10.0, 1.0e6, 3};
    case LoadKind::Wind: return {10.0, 1.0e4, 4};
    case LoadKind::Speed: return {4.43, 1000.0, 4};
    case LoadKind::FlowSpeed: return {1.0, 1.0e4, 5};
    case LoadKind::FlowVolume: return {10.0, 1.0e7, 5};
    case LoadKind::Fan: return {20.0, 1.0e6, 3};
    case LoadKind::FlowPressure: return {0.0, 1.0e6, 6};
    }
    return {1.0, kLargest, 3};
}

template <typename Item>
Item* ById(std::vector<Item>& items, int id) {
    const auto it = std::find_if(items.begin(), items.end(), [id](const Item& item) { return item.id == id; });
    return it == items.end() ? nullptr : &*it;
}

template <typename Item>
void Put(std::vector<Item>& items, const Item& item) {
    if (auto* old = ById(items, item.id)) {
        *old = item;
    } else {
        items.push_back(item);
    }
}

/// The temperatures for the plastic of the study, where they are known.
void UseCommonHeat(simulation::Study& study) {
    if (const auto* heat = simulation::HeatFor(study.material.name)) {
        const double grip = study.printing.heat.grip;
        study.printing.heat = *heat;
        study.printing.heat.grip = grip;
    }
}

} // namespace

// --- Shared by the panels ---

PickField* Simulation::AddFaces(ParameterDialog& panel, const Study& study, const std::vector<std::string>& ids, bool isNew, bool isOptional) {
    PickField field;
    field.optional = isOptional;
    const auto bodies = simulation::BodiesOf(study);
    const auto takes = [&bodies](const std::string& id) { return std::ranges::find(bodies, id) != bodies.end(); };
    field.request = tr("Select faces of %1").arg(NamesOf(study));
    field.manyBodies = bodies.size() > 1;
    field.kinds = {SelectionKind::Face};
    field.many = true;
    if (isNew) {
        // What was selected before the command
        for (const auto& item : workspace_.selectedItems_) {
            if (item.kind == SelectionKind::Face && takes(item.bodyId)) {
                field.items.push_back(item);
            }
        }
    }
    for (const auto& id : ids) {
        if (const auto index = FaceIndex(study, id)) {
            const auto face = simulation::BodyAndFace(study, id);
            field.items.push_back({SelectionKind::Face, face.bodyId, face.faceId, *index, face.faceId});
        }
    }
    return panel.AddPickField(QStringLiteral("faces"), tr("Faces:"), std::move(field));
}

QString Simulation::FacesProblem(const Study& study, const PickField& faces) const {
    const auto bodies = simulation::BodiesOf(study);
    if (std::ranges::all_of(faces.items, [&bodies](const auto& item) { return std::ranges::find(bodies, item.bodyId) != bodies.end(); })) {
        return {};
    }
    return (bodies.size() == 1 ? tr("The study %1 is about %2. Select faces of that body.") : tr("The study %1 is about %2. Select faces of these bodies."))
        .arg(Text(study.name), NamesOf(study));
}

std::vector<std::string> Simulation::FaceKeys(const Study& study, const PickField& faces) {
    std::vector<std::string> keys;
    for (const auto& item : faces.items) {
        if (item.kind == SelectionKind::Face) {
            keys.push_back(simulation::FaceKey(study, item.bodyId, item.subId));
        }
    }
    return keys;
}

void Simulation::Follow(ParameterDialog& panel, std::function<Study()> current) {
    ClearResult(); // Faces are picked on the model.
    const auto show = [this, current]() {
        const Study study = current();
        ShowSymbols(&study);
    };
    connect(&panel, &ParameterDialog::ValueChanged, this, show);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
    show();
}

void Simulation::EndPanel() {
    workspace_.Select({});
    workspace_.ResetPicking();
    UpdateView();
}

// --- Studies ---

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

void Simulation::OnMaterial(int part) {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    const auto bodies = simulation::BodiesOf(*study);
    std::vector<simulation::Material> materials; // One for each body
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        materials.push_back(simulation::MaterialOf(*study, i));
    }
    auto shown = std::min(static_cast<std::size_t>(std::max(part, 0)), bodies.size() - 1);
    ParameterDialog panel(tr("Study Material"), &workspace_);
    QComboBox* body = nullptr;
    if (bodies.size() > 1) {
        QStringList parts;
        for (const auto& id : bodies) {
            parts << workspace_.NameOfPart(id);
        }
        body = panel.AddChoice(QStringLiteral("materialPart"), tr("Body:"), parts);
        body->setCurrentIndex(static_cast<int>(shown));
    }
    const auto& m = materials[shown];
    std::vector<materials::Material> known = OwnMaterials();
    known.insert(known.end(), materials::Library().begin(), materials::Library().end());
    QStringList names;
    for (const auto& material : known) {
        names << Text(material.name);
    }
    names << tr("My own values");
    const auto placeOf = [&known](const simulation::Material& used) {
        return static_cast<int>(std::ranges::find_if(known, [&used](const auto& material) { return IsFrom(used, material); }) - known.begin());
    };
    auto* choice = panel.AddChoice(QStringLiteral("studyMaterial"), tr("Material:"), names);
    choice->setCurrentIndex(placeOf(m));
    choice->setEditable(true); // To search in the list
    choice->setInsertPolicy(QComboBox::NoInsert);
    choice->setInputMethodHints(Qt::ImhNoPredictiveText); // A word that Android's keyboard has not finished does not search.
    choice->completer()->setCompletionMode(QCompleter::PopupCompletion);
    choice->completer()->setFilterMode(Qt::MatchContains);
    choice->completer()->popup()->setMinimumWidth(320); // The names are longer than the field
    auto* name = panel.AddText(QStringLiteral("materialName"), tr("Name:"), Text(m.name));
    auto* young = panel.AddNumber(QStringLiteral("youngModulus"), tr("Stiffness (Young):"), tr(" MPa"), m.youngMPa, 0.0, 1.0e8, 2);
    auto* poisson = panel.AddNumber(QStringLiteral("poissonRatio"), tr("Poisson's ratio:"), {}, m.poisson, 0.0, 0.499, 3);
    auto* density = panel.AddNumber(QStringLiteral("density"), tr("Density:"), tr(" kg/m³"), m.densityKgM3, 0.0, 1.0e6, 2);
    auto* yield = panel.AddNumber(QStringLiteral("yieldStrength"), tr("Strength (yield):"), tr(" MPa"), m.yieldMPa, 0.0, 1.0e6, 2);
    auto* breaks = panel.AddNumber(QStringLiteral("breakStrength"), tr("Strength (break):"), tr(" MPa"), m.breakMPa, 0.0, 1.0e6, 2);
    auto* stretch = panel.AddNumber(QStringLiteral("breakStretch"), tr("Stretch at break:"), tr(" %"), 100.0 * m.breakStretch, 0.0, 1.0e4, 2);
    for (auto* field : {breaks, stretch}) {
        panel.SetShown(field, study->kind == StudyKind::Stress && study->yields);
    }
    auto* conductivity = panel.AddNumber(QStringLiteral("conductivity"), tr("Heat conduction:"), tr(" W/(m K)"), m.conductivityWmK, 0.0, 1.0e5, 3);
    auto* across = panel.AddNumber(QStringLiteral("acrossConductivity"), tr("Through its thickness:"), tr(" W/(m K)"), m.acrossWmK, 0.0, 1.0e5, 3);
    across->setToolTip(tr("Circuit boards carry heat well along their copper layers, but badly from one side to the other. 0 is the same in all directions."));
    panel.SetShown(across, study->kind == StudyKind::Cooling);
    auto* expansion = panel.AddNumber(QStringLiteral("expansion"), tr("Growth per million K:"), {}, m.expansionPerK * 1.0e6, -1000.0, 1000.0, 3);
    auto* note = panel.AddNote(QStringLiteral("materialNote"));
    const auto own = [&]() { return choice->currentIndex() == names.size() - 1; };
    const auto picked = [&]() -> const materials::Material& { return known.at(static_cast<std::size_t>(choice->currentIndex())); };
    // Values that the library does not have stay open for typing.
    const auto show = [&]() {
        const auto open = own() ? OpenValues{true, true, true, true, true, true, true, true} : MissingValues(picked());
        name->setEnabled(own());
        young->setEnabled(open.young);
        poisson->setEnabled(open.poisson);
        density->setEnabled(open.density);
        yield->setEnabled(open.yield);
        conductivity->setEnabled(open.conductivity);
        across->setEnabled(own());
        expansion->setEnabled(open.expansion);
        breaks->setEnabled(open.breakStrength);
        stretch->setEnabled(open.breakStretch);
        QStringList text;
        if (!own() && (picked().category == "Wood" || picked().category == "Timber and Panels" || picked().category == "Composite")) {
            text << tr("Calculated as equally stiff in all directions, but it is weaker across the grain or the fibers.");
        }
        if (!own() && (open.young || open.poisson || open.yield || open.conductivity || open.expansion)) {
            text << tr("The fields that you can fill in have no known value. 0 means not known.");
        }
        if (!own() && open.poisson) {
            text << tr("Without one, Poisson's ratio is taken as 0.3.");
        }
        if (!own() && !picked().note.empty()) {
            text << Text(picked().note); // Such as values that are only typical
        }
        note->setText(text.join(QLatin1Char(' ')));
        note->setVisible(!text.isEmpty());
    };
    show();
    const auto fill = [&](const simulation::Material& values) {
        name->setText(Text(values.name));
        young->setValue(values.youngMPa);
        poisson->setValue(values.poisson);
        density->setValue(values.densityKgM3);
        yield->setValue(values.yieldMPa);
        breaks->setValue(values.breakMPa);
        stretch->setValue(100.0 * values.breakStretch);
        conductivity->setValue(values.conductivityWmK);
        across->setValue(values.acrossWmK);
        expansion->setValue(values.expansionPerK * 1.0e6);
    };
    connect(choice, &QComboBox::currentIndexChanged, &panel, [&]() {
        if (choice->currentIndex() < 0) {
            return;
        }
        if (!own()) {
            fill(simulation::FromLibrary(picked()));
        }
        show();
    });
    const auto read = [&]() {
        simulation::Material now = materials[shown];
        const auto open = own() ? OpenValues{true, true, true, true, true, true, true, true} : MissingValues(picked());
        if (own()) {
            const QString typed = name->text().trimmed();
            now.name = typed.isEmpty() ? tr("My own values").toStdString() : typed.toStdString();
        } else {
            now = simulation::FromLibrary(picked()); // With all digits
        }
        const auto take = [](bool typed, double& value, double entered) { value = typed ? entered : value; };
        take(open.young, now.youngMPa, young->value());
        take(open.poisson, now.poisson, poisson->value());
        take(open.density, now.densityKgM3, density->value());
        take(open.yield, now.yieldMPa, yield->value());
        take(open.breakStrength, now.breakMPa, breaks->value());
        take(open.breakStretch, now.breakStretch, stretch->value() / 100.0);
        take(own(), now.acrossWmK, across->value());
        take(open.conductivity, now.conductivityWmK, conductivity->value());
        take(open.expansion, now.expansionPerK, expansion->value() * 1.0e-6);
        return now;
    };
    if (body) {
        connect(body, &QComboBox::currentIndexChanged, &panel, [&](int next) {
            // The text of the field can be one that is not in the list. The material before it then stays.
            if (choice->currentIndex() >= 0) {
                materials[shown] = read();
            }
            shown = static_cast<std::size_t>(std::max(next, 0));
            const auto values = materials[shown];
            {
                const QSignalBlocker quiet(choice);
                choice->setCurrentIndex(placeOf(values));
                choice->setEditText(choice->itemText(choice->currentIndex()));
            }
            fill(values);
            show();
        });
    }
    panel.SetCheck([&]() {
        const QString typed = choice->currentText().trimmed();
        if (typed == choice->itemText(choice->currentIndex())) {
            return QString();
        }
        const int found = choice->findText(typed, Qt::MatchFixedString);
        if (found < 0) {
            return tr("There is no material with the name %1. Choose one from the list.").arg(typed);
        }
        choice->setCurrentIndex(found);
        return QString();
    });
    if (!panel.Run()) {
        EndPanel();
        return;
    }
    const std::string nameBefore = study->material.name;
    materials[shown] = read();
    study->material = materials.front();
    for (std::size_t i = 1; i < materials.size(); ++i) {
        study->others[i - 1].material = materials[i];
    }
    if (study->material.name != nameBefore) {
        UseCommonHeat(*study);
    }
    const QString name2 = Text(materials[shown].name);
    const QString message = bodies.size() == 1 ? tr("The study uses %1.").arg(name2) : tr("The study uses %1 for %2.").arg(name2, workspace_.NameOfPart(bodies[shown]));
    EndPanel();
    Store(std::move(*study), 0, message);
}

void Simulation::OnPrinting() {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (!simulation::UsesPrinting(study->kind)) {
        workspace_.Refuse(tr("Only studies of stress, vibration, buckling and warping use this. Studies with heat take a printed part as solid."));
        return;
    }
    const auto& presets = simulation::LayerPresets();
    const auto* measured = simulation::PresetFor(study->material.name);
    auto& p = study->printing;
    simulation::Printing fresh; // As in a study in which nobody has chosen these values yet
    fresh.on = p.on;
    fresh.heat = p.heat;
    const bool first = p == fresh;
    if (first && measured) {
        p.layerStiffness = measured->stiffness;
        p.layerStrength = measured->strength;
        p.layerShear = measured->shear;
    }
    ParameterDialog panel(tr("3D Printing"), &workspace_);
    auto* on = panel.AddCheck(QStringLiteral("printed"), tr("The body is 3D printed"), p.on || first);

    auto* up = panel.AddChoice(QStringLiteral("printUp"), tr("Upward:"),
                               {tr("X"), tr("-X"), tr("Y"), tr("-Y"), tr("Z"), tr("-Z"), tr("Other direction")});
    std::array<QDoubleSpinBox*, 3> parts{};
    const std::array values{p.up.x, p.up.y, p.up.z};
    for (std::size_t i = 0; i < 3; ++i) {
        const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
        parts[i] = panel.AddNumber(QStringLiteral("printUp%1").arg(axis), tr("%1 part:").arg(axis), {}, values[i], -1.0e6, 1.0e6, 4);
    }
    const auto axis = std::ranges::find_if(kAxes, [&p](const Vec3& a) { return a.x == p.up.x && a.y == p.up.y && a.z == p.up.z; });
    up->setCurrentIndex(static_cast<int>(axis - kAxes.begin())); // The last entry when it is none of them

    QStringList names;
    int current = static_cast<int>(presets.size());
    for (const auto& known : presets) {
        if (known.stiffness == p.layerStiffness && known.strength == p.layerStrength && known.shear == p.layerShear &&
            (!measured || measured == &known)) {
            current = static_cast<int>(names.size());
        }
        names << QString::fromUtf8(known.name);
    }
    names << tr("My own values");
    auto* layers = panel.AddChoice(QStringLiteral("layerValues"), tr("Between the layers:"), names);
    layers->setCurrentIndex(current);
    const auto percent = [&panel](const char* name, const QString& label, double value, double least) {
        return panel.AddNumber(QString::fromLatin1(name), label, tr(" %"), 100.0 * value, least, 100.0, 1);
    };
    auto* stiffness = percent("layerStiffness", tr("Stiffness:"), p.layerStiffness, 1.0);
    auto* strength = percent("layerStrength", tr("Strength:"), p.layerStrength, 1.0);
    auto* shear = percent("layerShear", tr("Shear strength:"), p.layerShear, 1.0);
    auto* note = panel.AddNote(QStringLiteral("layerNote"));

    auto* infill = percent("infill", tr("Infill:"), p.infill, 5.0);
    QStringList patterns;
    for (const auto pattern : kInfillPatterns) {
        patterns << tr(simulation::TitleOf(pattern));
    }
    auto* pattern = panel.AddChoice(QStringLiteral("infillPattern"), tr("Pattern:"), patterns);
    pattern->setCurrentIndex(static_cast<int>(std::ranges::find(kInfillPatterns, p.pattern) - kInfillPatterns.begin()));
    auto* angle = panel.AddAngle(QStringLiteral("infillAngle"), tr("Infill angle:"), p.infillAngle, -360.0, 360.0);
    auto* wall = panel.AddLength(QStringLiteral("printWall"), tr("Wall thickness:"), p.wall, 0.0, 1000.0);
    auto* flat = panel.AddLength(QStringLiteral("printTop"), tr("Top and bottom:"), p.topAndBottom, 0.0, 1000.0);
    auto* denser = panel.AddCheck(QStringLiteral("keepDenser"), tr("Keep the denser infill where the load is high"), true);
    const bool warps = study->kind == StudyKind::Warping;
    const auto celsius = [&panel](const char* name, const QString& label, double value) {
        return panel.AddNumber(QString::fromLatin1(name), label, tr(" °C"), value, -50.0, 500.0, 1);
    };
    auto* sets = celsius("plasticSets", tr("Plastic sets at:"), p.heat.sets);
    auto* bed = celsius("printBed", tr("Print bed:"), p.heat.bed);
    auto* air = celsius("printAir", tr("Air around the part:"), p.heat.air);
    auto* grip = panel.AddNumber(QStringLiteral("bedGrip"), tr("Bed lets go at:"), tr(" MPa"), p.heat.grip, 0.0, 1000.0, 3);
    grip->setSpecialValueText(tr("Never"));
    panel.AddNote(QStringLiteral("printNote"))
        ->setText(tr("An estimate. The printer, the temperature and the brand of the plastic change the real strength."));

    const auto own = [&]() { return layers->currentIndex() == static_cast<int>(presets.size()); };
    const auto show = [&]() {
        const bool active = on->isChecked();
        const bool filled = active && infill->value() < 100.0;
        for (QWidget* input : std::initializer_list<QWidget*>{up, layers, stiffness, strength, shear, infill}) {
            panel.SetShown(input, active);
        }
        for (auto* part : parts) {
            panel.SetShown(part, active && up->currentIndex() == static_cast<int>(kAxes.size()));
        }
        for (QWidget* input : std::initializer_list<QWidget*>{pattern, angle, wall, flat}) {
            panel.SetShown(input, filled);
        }
        panel.SetShown(denser, filled && !p.denser.IsEmpty());
        for (QWidget* input : std::initializer_list<QWidget*>{sets, bed, air, grip}) {
            panel.SetShown(input, active && warps);
        }
        for (auto* input : {stiffness, strength, shear}) {
            input->setEnabled(own());
        }
        if (!own()) {
            note->setText(tr("Measured. In percent of the values along the layers. Source: %1.")
                              .arg(QString::fromUtf8(presets.at(static_cast<std::size_t>(layers->currentIndex())).source)));
        } else if (!measured) {
            note->setText(tr("In percent of the values along the layers. SPARK3D has no measured values for %1, so test your own prints.")
                              .arg(study->material.name.empty() ? tr("this material") : Text(study->material.name)));
        } else {
            note->setText(tr("In percent of the values along the layers."));
        }
        note->setVisible(active);
    };
    connect(on, &QCheckBox::toggled, &panel, show);
    connect(up, &QComboBox::currentIndexChanged, &panel, show);
    connect(infill, &QDoubleSpinBox::valueChanged, &panel, show);
    connect(layers, &QComboBox::currentIndexChanged, &panel, [&]() {
        if (!own()) {
            const auto& known = presets.at(static_cast<std::size_t>(layers->currentIndex()));
            stiffness->setValue(100.0 * known.stiffness);
            strength->setValue(100.0 * known.strength);
            shear->setValue(100.0 * known.shear);
        }
        show();
    });
    show();

    const auto read = [&]() {
        simulation::Printing now = p;
        now.on = on->isChecked();
        const auto choice = static_cast<std::size_t>(up->currentIndex());
        now.up = choice < kAxes.size() ? kAxes.at(choice) : Vec3{parts[0]->value(), parts[1]->value(), parts[2]->value()};
        if (own()) {
            now.layerStiffness = stiffness->value() / 100.0;
            now.layerStrength = strength->value() / 100.0;
            now.layerShear = shear->value() / 100.0;
        } else {
            const auto& known = presets.at(static_cast<std::size_t>(layers->currentIndex()));
            now.layerStiffness = known.stiffness;
            now.layerStrength = known.strength;
            now.layerShear = known.shear;
        }
        now.infill = infill->value() / 100.0;
        now.pattern = kInfillPatterns.at(static_cast<std::size_t>(pattern->currentIndex()));
        now.infillAngle = angle->value();
        now.wall = wall->value();
        now.topAndBottom = flat->value();
        now.heat.sets = sets->value();
        now.heat.bed = bed->value();
        now.heat.air = air->value();
        now.heat.grip = grip->value();
        const auto smallest = std::ranges::min_element(now.denser.densities);
        if (!denser->isChecked() || now.pattern != p.pattern || (smallest != now.denser.densities.end() && *smallest <= now.infill)) {
            now.denser = {}; // It was made for another infill.
        }
        return now;
    };
    panel.SetCheck([&]() {
        const auto now = read();
        const auto problem = now.on ? simulation::ProblemWith(now) : std::string();
        return problem.empty() ? QString() : Text(problem + ".");
    });
    const bool accepted = panel.Run();
    if (accepted) {
        p = read();
    }
    EndPanel();
    if (accepted) {
        const QString message = p.on ? tr("The study takes the body as 3D printed.") : tr("The study takes the body as solid, not printed.");
        Store(std::move(*study), 0, message);
    }
}

void Simulation::OnFluid() {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (study->kind == StudyKind::Cooling) {
        OnSurroundings();
        return;
    }
    if (study->kind != StudyKind::Flow) {
        workspace_.Refuse(tr("Only a flow study has a fluid. Start one with New Study."));
        return;
    }
    auto& fluid = study->fluid;
    const auto& library = simulation::FluidLibrary();
    ParameterDialog panel(tr("Fluid"), &workspace_);
    QStringList names;
    int current = static_cast<int>(library.size());
    for (const auto& known : library) {
        if (known == fluid) {
            current = static_cast<int>(names.size());
        }
        names << Text(known.name);
    }
    names << tr("My own values");
    auto* choice = panel.AddChoice(QStringLiteral("fluid"), tr("Fluid:"), names);
    choice->setCurrentIndex(current);
    auto* name = panel.AddText(QStringLiteral("fluidName"), tr("Name:"), Text(fluid.name));
    auto* density = panel.AddNumber(QStringLiteral("fluidDensity"), tr("Density:"), tr(" kg/m³"), fluid.densityKgM3, 0.0, 1.0e5, 4);
    auto* viscosity = panel.AddNumber(QStringLiteral("viscosity"), tr("Viscosity:"), tr(" mPa s"), fluid.viscosityMPas, 0.0, 1.0e7, 6);
    const auto own = [&]() { return choice->currentIndex() == names.size() - 1; };
    const auto fill = [&]() {
        if (!own()) {
            const auto& known = library.at(static_cast<std::size_t>(choice->currentIndex()));
            name->setText(Text(known.name));
            density->setValue(known.densityKgM3);
            viscosity->setValue(known.viscosityMPas);
        }
        for (QWidget* input : std::initializer_list<QWidget*>{name, density, viscosity}) {
            input->setEnabled(own());
        }
    };
    connect(choice, &QComboBox::currentIndexChanged, &panel, fill);
    fill();
    panel.SetCheck([&]() {
        return density->value() > 0.0 && viscosity->value() > 0.0 ? QString() : tr("The density and the viscosity must be greater than 0.");
    });
    if (!panel.Run()) {
        EndPanel();
        return;
    }
    if (own()) {
        const QString typed = name->text().trimmed();
        fluid = {typed.isEmpty() ? tr("My own values").toStdString() : typed.toStdString(), density->value(), viscosity->value()};
    } else {
        fluid = library.at(static_cast<std::size_t>(choice->currentIndex()));
    }
    const QString message = tr("The study uses %1.").arg(Text(fluid.name));
    EndPanel();
    Store(std::move(*study), 0, message);
}

// --- Supports ---

bool Simulation::SupportPanel(const Study& study, simulation::Support& support, bool isNew) {
    ParameterDialog panel(tr(simulation::TitleOf(support.kind)), &workspace_);
    auto* faces = AddFaces(panel, study, support.faceIds, isNew);
    auto* name = panel.AddText(QStringLiteral("itemName"), tr("Name:"), Text(support.name));
    std::vector<std::function<void(simulation::Support&)>> reads;
    if (support.kind == SupportKind::Pin) {
        auto* radial = panel.AddCheck(QStringLiteral("holdsRadial"), tr("Hold across the axis"), support.holdsRadial);
        auto* axial = panel.AddCheck(QStringLiteral("holdsAxial"), tr("Hold along the axis"), support.holdsAxial);
        auto* turning = panel.AddCheck(QStringLiteral("holdsTurning"), tr("Stop it from turning"), support.holdsTurning);
        reads.push_back([radial, axial, turning](simulation::Support& s) {
            s.holdsRadial = radial->isChecked();
            s.holdsAxial = axial->isChecked();
            s.holdsTurning = turning->isChecked();
        });
    }
    if (support.kind == SupportKind::Displacement) {
        for (std::size_t i = 0; i < 3; ++i) {
            const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
            const auto& given = support.displacement[i];
            auto* on = panel.AddCheck(QStringLiteral("moves%1").arg(axis), tr("Set the movement along %1").arg(axis), given.has_value());
            auto* distance = panel.AddLength(QStringLiteral("distance%1").arg(axis), tr("%1 distance:").arg(axis), given.value_or(0.0), -1.0e5, 1.0e5);
            panel.SetShown(distance, on->isChecked());
            connect(on, &QCheckBox::toggled, &panel, [&panel, distance](bool checked) { panel.SetShown(distance, checked); });
            reads.push_back([on, distance, i](simulation::Support& s) {
                s.displacement[i] = on->isChecked() ? std::optional(distance->value()) : std::nullopt;
            });
        }
    }
    const auto read = [&]() {
        simulation::Support now = support;
        now.faceIds = FaceKeys(study, *faces);
        if (const auto text = name->text().trimmed(); !text.isEmpty()) {
            now.name = text.toStdString();
        }
        for (const auto& write : reads) {
            write(now);
        }
        return now;
    };
    panel.SetCheck([&]() -> QString {
        const auto now = read();
        if (const QString problem = FacesProblem(study, *faces); !problem.isEmpty()) {
            return problem;
        }
        if (now.kind == SupportKind::Pin) {
            for (const auto& item : faces->items) {
                for (const auto& face : workspace_.session_.ListFaces(item.bodyId)) {
                    if (face.currentIndex == item.occtIndex && face.info.surfaceType != kernel::FaceSurfaceType::Cylinder) {
                        return tr("A pin holds round faces. Select the wall of a hole or of a shaft.");
                    }
                }
            }
            if (!now.holdsRadial && !now.holdsAxial && !now.holdsTurning) {
                return tr("Choose what the pin holds.");
            }
        }
        if (now.kind == SupportKind::Displacement &&
            std::none_of(now.displacement.begin(), now.displacement.end(), [](const auto& d) { return d.has_value(); })) {
            return tr("Set the movement along at least one axis.");
        }
        return {};
    });
    Follow(panel, [&]() {
        Study now = study;
        Put(now.supports, read());
        return now;
    });
    const bool accepted = panel.Run();
    if (accepted) {
        support = read();
    }
    EndPanel();
    return accepted;
}

void Simulation::OnSupport(SupportKind kind) {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    simulation::Support support;
    support.id = editor_.Get().nextId;
    support.kind = kind;
    support.name = FreshName(study->supports, simulation::TitleOf(kind));
    if (SupportPanel(*study, support, true)) {
        study->supports.push_back(support);
        Store(std::move(*study), support.id + 1, tr("Added %1.").arg(Text(support.name)));
    }
}

// --- Loads ---

bool Simulation::LoadPanel(const Study& study, simulation::Load& load, bool isNew) {
    ParameterDialog panel(tr(simulation::TitleOf(load.kind)), &workspace_);
    PickField* faces = simulation::NeedsFaces(load.kind) ? AddFaces(panel, study, load.faceIds, isNew) : nullptr;
    auto* name = panel.AddText(QStringLiteral("itemName"), tr("Name:"), Text(load.name));
    const auto preset = PresetOf(load.kind);
    const bool hits = load.kind == LoadKind::Speed;
    const auto bodies = simulation::BodiesOf(study);
    QComboBox* target = nullptr;
    QComboBox* mover = nullptr;
    QComboBox* given = nullptr;
    if (hits) {
        target = panel.AddChoice(QStringLiteral("impactTarget"), tr("Hits:"), {tr("A hard floor"), tr("Another part of the study"), tr("Its own supports, which stop it")});
        target->setCurrentIndex(load.hitsFloor || (isNew && bodies.size() < 2 && study.supports.empty()) ? 0 : bodies.size() > 1 ? 1 : 2);
        QStringList names;
        for (const auto& id : bodies) {
            names << workspace_.NameOfPart(id);
        }
        mover = panel.AddChoice(QStringLiteral("impactMover"), tr("Moving part:"), names);
        const auto place = std::ranges::find(bodies, load.bodyId);
        mover->setCurrentIndex(place == bodies.end() ? 0 : static_cast<int>(place - bodies.begin()));
        given = panel.AddChoice(QStringLiteral("impactGiven"), tr("How fast:"), {tr("By the height of the fall"), tr("By the speed")});
        given->setCurrentIndex(isNew ? 0 : 1);
    }
    // Tiny loads would vanish in the rounding of the field.
    auto* magnitude = panel.AddNumber(QStringLiteral("magnitude"), hits ? tr("Speed:") : load.kind == LoadKind::Fan ? tr("Moves:") : tr("Size:"), QStringLiteral(" ") + QString::fromUtf8(simulation::UnitOf(load.kind)),
                                      load.magnitude, -preset.largest, preset.largest, preset.decimals);
    QDoubleSpinBox* height = nullptr;
    QDoubleSpinBox* friction = nullptr;
    if (hits) {
        constexpr double kTwice = 2.0 * 9.80665 * 1.0e-3; // Speed squared for each mm of the fall
        height = panel.AddLength(QStringLiteral("dropHeight"), tr("Height:"), load.magnitude * load.magnitude / kTwice, 0.0, 1.0e8, 3);
        friction = panel.AddNumber(QStringLiteral("floorFriction"), tr("Friction:"), {}, load.friction, 0.0, 2.0, 3);
        auto* note = panel.AddNote(QStringLiteral("loadNote"));
        const auto show = [&panel, target, mover, given, magnitude, height, friction, note, count = bodies.size()]() {
            const bool falls = given->currentIndex() == 0;
            panel.SetShown(mover, target->currentIndex() == 1 && count > 1);
            panel.SetShown(friction, target->currentIndex() == 0);
            panel.SetShown(height, falls);
            panel.SetShown(magnitude, !falls);
            if (falls) {
                const QSignalBlocker quiet(magnitude);
                magnitude->setValue(std::sqrt(kTwice * height->value()));
            }
            note->setText(falls ? tr("It hits with %1 m/s.").arg(QLocale().toString(magnitude->value(), 'f', 2)) : tr("The parts start where they first touch."));
        };
        connect(&panel, &ParameterDialog::ValueChanged, &panel, show);
        show();
    }
    if (load.kind == LoadKind::Wind) {
        panel.AddNote(QStringLiteral("loadNote"))->setText(tr("The direction is the one that the fluid flows to."));
    } else if (load.kind == LoadKind::FlowSpeed || load.kind == LoadKind::FlowVolume) {
        panel.AddNote(QStringLiteral("loadNote"))->setText(tr("Pick the flat face around the hole. A negative size lets the fluid out."));
    } else if (load.kind == LoadKind::FlowPressure) {
        panel.AddNote(QStringLiteral("loadNote"))->setText(tr("Pick the flat face around the hole. 0 is an open end."));
    }
    QComboBox* source = nullptr;
    if (load.kind == LoadKind::HeatSource && bodies.size() > 1) {
        QStringList names{tr("All parts")};
        for (const auto& id : bodies) {
            names << workspace_.NameOfPart(id);
        }
        source = panel.AddChoice(QStringLiteral("heatPart"), tr("Heat from:"), names);
        source->setCurrentIndex(static_cast<int>(load.bodyId.empty() ? 0 : std::ranges::find(bodies, load.bodyId) - bodies.begin() + 1));
    }
    QDoubleSpinBox* ambient = nullptr;
    if (load.kind == LoadKind::Convection) {
        ambient = panel.AddNumber(QStringLiteral("ambient"), tr("Air or liquid at:"), tr(" °C"), load.ambient, -273.15, 5000.0, 2);
    }
    QDoubleSpinBox* diameter = nullptr;
    std::array<QDoubleSpinBox*, 3> at{};
    PickField* opening = nullptr; // Of a fan. A click on a hole or a wall puts it there
    std::vector<std::string> facesBefore = load.faceIds;
    if (load.kind == LoadKind::HeatSpot) {
        diameter = panel.AddLength(QStringLiteral("spotDiameter"), tr("Diameter:"), load.diameter, 0.01, 1.0e5);
        const std::array values{load.at.x, load.at.y, load.at.z};
        for (std::size_t i = 0; i < 3; ++i) {
            const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
            at[i] = panel.AddLength(QStringLiteral("spot%1").arg(axis), tr("Middle %1:").arg(axis), values[i], -1.0e6, 1.0e6, 4);
        }
        // A new face takes the spot to its middle.
        const auto follow = [this, &study, &facesBefore, faces, at]() {
            const auto now = FaceKeys(study, *faces);
            if (now == facesBefore) {
                return;
            }
            facesBefore = now;
            const auto index = now.empty() ? std::nullopt : FaceIndex(study, now.back());
            const auto shape = workspace_.session_.GetBodyShape(faces->BodyId());
            if (!index || !shape) {
                return;
            }
            const auto places = kernel::KernelAdapter::SampleFace(shape.value, *index, 9);
            if (places.empty()) {
                return;
            }
            kernel::Vec3 middle;
            for (const auto& p : places) {
                middle.x += p.at.x / static_cast<double>(places.size());
                middle.y += p.at.y / static_cast<double>(places.size());
                middle.z += p.at.z / static_cast<double>(places.size());
            }
            // The average is beside a round face and in the hole of a ring.
            const auto nearest = std::ranges::min_element(places, {}, [&middle](const auto& p) {
                return std::hypot(p.at.x - middle.x, p.at.y - middle.y, p.at.z - middle.z);
            });
            at[0]->setValue(nearest->at.x);
            at[1]->setValue(nearest->at.y);
            at[2]->setValue(nearest->at.z);
        };
        connect(&panel, &ParameterDialog::ValueChanged, &panel, follow);
        follow();
    }

    if (load.kind == LoadKind::Fan) {
        PickField field;
        field.optional = true;
        field.manyBodies = true;
        field.request = tr("Click a round hole or a wall");
        field.kinds = {SelectionKind::Edge, SelectionKind::Face};
        const auto& selected = workspace_.selectedItems_;
        if (isNew && selected.size() == 1 && (selected[0].kind == SelectionKind::Edge || selected[0].kind == SelectionKind::Face)) {
            field.items = selected; // From before the command
        }
        opening = panel.AddPickField(QStringLiteral("fanPlace"), tr("Place:"), std::move(field));
        diameter = panel.AddLength(QStringLiteral("fanDiameter"), tr("Diameter:"), load.diameter, 0.01, 1.0e5);
        const std::array values{load.at.x, load.at.y, load.at.z};
        for (std::size_t i = 0; i < 3; ++i) {
            const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
            at[i] = panel.AddLength(QStringLiteral("fan%1").arg(axis), tr("Middle %1:").arg(axis), values[i], -1.0e6, 1.0e6, 4);
        }
        panel.AddNote(QStringLiteral("loadNote"))->setText(tr("Click the edge or the inside of a round hole, or a flat wall, to put the fan there, or type its place. The direction is the one that it blows to."));
    }

    const bool turning = load.kind == LoadKind::Moment || load.kind == LoadKind::Spin;
    const bool needsDirection = turning || load.kind == LoadKind::Force || load.kind == LoadKind::Bearing || load.kind == LoadKind::Gravity ||
                                load.kind == LoadKind::Wind || load.kind == LoadKind::Fan || hits;
    const bool canFollowFace = turning || load.kind == LoadKind::Force;
    QComboBox* direction = nullptr;
    std::array<QDoubleSpinBox*, 3> parts{};
    if (needsDirection) {
        QStringList items;
        if (canFollowFace) {
            items << (turning ? tr("Axis of the face") : tr("Against the face"));
        }
        items << tr("X") << tr("-X") << tr("Y") << tr("-Y") << tr("Z") << tr("-Z") << tr("Other direction");
        direction = panel.AddChoice(QStringLiteral("direction"), turning ? tr("Around:") : tr("Direction:"), items);
        const int first = canFollowFace ? 1 : 0;
        const int other = static_cast<int>(items.size()) - 1;
        const std::array values{load.direction.x, load.direction.y, load.direction.z};
        for (std::size_t i = 0; i < 3; ++i) {
            const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
            parts[i] = panel.AddNumber(QStringLiteral("direction%1").arg(axis), tr("%1 part:").arg(axis), {}, values[i], -1.0e6, 1.0e6, 4);
        }
        int current = other;
        if (load.along == LoadDirection::Face && canFollowFace) {
            current = 0;
        } else {
            for (std::size_t i = 0; i < kAxes.size(); ++i) {
                const auto& axis = kAxes.at(i);
                if (axis.x == load.direction.x && axis.y == load.direction.y && axis.z == load.direction.z) {
                    current = first + static_cast<int>(i);
                }
            }
        }
        direction->setCurrentIndex(current);
        const auto show = [&panel, parts, direction, other]() {
            for (auto* part : parts) {
                panel.SetShown(part, direction->currentIndex() == other);
            }
        };
        connect(direction, &QComboBox::currentIndexChanged, &panel, show);
        show();
    }
    if (opening) {
        auto place = [this, opening, diameter, at, direction, before = std::string()]() mutable {
            const std::string now = opening->items.empty() ? std::string() : opening->items.back().subId;
            if (now == before) {
                return;
            }
            before = now;
            if (!now.empty()) {
                PlaceFan(opening->items.back(), *diameter, at, *direction);
            }
        };
        place(); // On what was selected before
        connect(&panel, &ParameterDialog::ValueChanged, &panel, std::move(place));
    }
    const auto read = [&]() {
        simulation::Load now = load;
        if (faces) {
            now.faceIds = FaceKeys(study, *faces);
        }
        if (const auto text = name->text().trimmed(); !text.isEmpty()) {
            now.name = text.toStdString();
        }
        now.magnitude = magnitude->value();
        if (hits) {
            now.hitsFloor = target->currentIndex() == 0;
            now.friction = friction->value();
            now.bodyId = target->currentIndex() == 1 ? bodies.at(static_cast<std::size_t>(std::max(0, mover->currentIndex()))) : std::string();
        }
        if (source) {
            now.bodyId = source->currentIndex() <= 0 ? std::string() : bodies.at(static_cast<std::size_t>(source->currentIndex() - 1));
        }
        if (ambient) {
            now.ambient = ambient->value();
        }
        if (diameter) {
            now.diameter = diameter->value();
            now.at = {at[0]->value(), at[1]->value(), at[2]->value()};
        }
        if (direction) {
            const int axis = direction->currentIndex() - (canFollowFace ? 1 : 0);
            now.along = axis < 0 ? LoadDirection::Face : LoadDirection::Vector;
            if (axis >= 0 && axis < static_cast<int>(kAxes.size())) {
                now.direction = kAxes.at(static_cast<std::size_t>(axis));
            } else if (axis >= 0) {
                now.direction = {parts[0]->value(), parts[1]->value(), parts[2]->value()};
            }
        }
        return now;
    };
    panel.SetCheck([&]() -> QString {
        const auto now = read();
        if (faces) {
            if (const QString problem = FacesProblem(study, *faces); !problem.isEmpty()) {
                return problem;
            }
        }
        // Zero is a real temperature and the pressure of an open end, but no real load.
        if (now.kind != LoadKind::Temperature && now.kind != LoadKind::FlowPressure && now.magnitude == 0.0) {
            return tr("Enter a size other than 0.");
        }
        if (hits && target->currentIndex() == 1 && bodies.size() < 2) {
            return tr("The study has only one part. Add the one that it hits with Edit Study.");
        }
        if ((now.kind == LoadKind::Convection || now.kind == LoadKind::Wind || now.kind == LoadKind::Fan || hits) && now.magnitude < 0.0) {
            return tr("The size must be greater than 0.");
        }
        if (now.kind == LoadKind::Temperature && now.magnitude < -273.15) {
            return tr("Nothing can be colder than -273.15 °C.");
        }
        if (now.along == LoadDirection::Vector && needsDirection && now.direction.x == 0.0 && now.direction.y == 0.0 && now.direction.z == 0.0) {
            return tr("Enter a direction.");
        }
        return {};
    });
    Follow(panel, [&]() {
        Study now = study;
        Put(now.loads, read());
        return now;
    });
    const bool accepted = panel.Run();
    if (accepted) {
        load = read();
    }
    EndPanel();
    return accepted;
}

void Simulation::OnLoad(LoadKind kind) {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (!simulation::Accepts(study->kind, kind)) {
        workspace_.Refuse(tr("A study of the kind %1 has no use for this.").arg(tr(simulation::TitleOf(study->kind))));
        return;
    }
    simulation::Load load;
    load.id = editor_.Get().nextId;
    load.kind = kind;
    load.name = FreshName(study->loads, simulation::TitleOf(kind));
    load.magnitude = PresetOf(kind).value;
    if (kind == LoadKind::Gravity || kind == LoadKind::Bearing || kind == LoadKind::Wind || kind == LoadKind::Fan) {
        load.along = LoadDirection::Vector;
    }
    if (kind == LoadKind::Fan) {
        load.diameter = 40.0;
        load.direction = {1.0, 0.0, 0.0};
        if (const auto box = BoxOf(*study)) { // In front of the parts
            load.at = {box->min.x, 0.5 * (box->min.y + box->max.y), 0.5 * (box->min.z + box->max.z)};
        }
    }
    if (kind == LoadKind::HeatSource) { // From the body that was selected before the command
        const auto bodies = simulation::BodiesOf(*study);
        for (const auto& item : workspace_.selectedItems_) {
            if (bodies.size() > 1 && std::ranges::find(bodies, item.bodyId) != bodies.end()) {
                load.bodyId = item.bodyId;
            }
        }
    }
    if (LoadPanel(*study, load, true)) {
        study->loads.push_back(load);
        Store(std::move(*study), load.id + 1, tr("Added %1.").arg(Text(load.name)));
    }
}

// --- Mesh ---

void Simulation::OnMeshSettings() {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    ParameterDialog panel(tr("Mesh Settings"), &workspace_);
    auto* automatic = panel.AddCheck(QStringLiteral("automaticSize"), tr("Choose the element size for me"), study->elementSize <= 0.0);
    auto* size = panel.AddLength(QStringLiteral("elementSize"), tr("Element size:"), study->elementSize > 0.0 ? study->elementSize : 5.0, 0.01, 1.0e5);
    panel.SetShown(size, !automatic->isChecked());
    connect(automatic, &QCheckBox::toggled, &panel, [&](bool on) { panel.SetShown(size, !on); });
    panel.AddNote(QStringLiteral("meshNote"))->setText(tr("Smaller elements give more exact results and take longer."));
    QDoubleSpinBox* holes = nullptr;
    if (study->kind != StudyKind::Flow && study->kind != StudyKind::Cooling) {
        holes = panel.AddLength(QStringLiteral("leftOutHoles"), tr("Leave out holes up to:"), study->leftOutHoles, 0.0, 1.0e5);
        panel.AddNote(QStringLiteral("holesNote"))->setText(tr("Many small holes take long. Leave them out where they don't matter. 0 keeps all."));
    }
    const bool accepted = panel.Run();
    const double chosen = automatic->isChecked() ? 0.0 : size->value();
    EndPanel();
    if (accepted) {
        study->elementSize = chosen;
        if (holes) {
            study->leftOutHoles = holes->value();
        }
        Store(std::move(*study), 0, chosen > 0.0 ? tr("The elements will be about %1 large.").arg(viewport::LengthText(chosen, workspace_.Unit()))
                                                 : tr("SPARK3D chooses the element size."));
    }
}

bool Simulation::LocalSizePanel(const Study& study, simulation::LocalSize& local, bool isNew) {
    ParameterDialog panel(tr("Local Size"), &workspace_);
    auto* faces = AddFaces(panel, study, local.faceIds, isNew);
    auto* size = panel.AddLength(QStringLiteral("elementSize"), tr("Element size:"), local.size, 0.01, 1.0e5);
    panel.SetCheck([&]() { return FacesProblem(study, *faces); });
    Follow(panel, [&]() { return study; });
    const bool accepted = panel.Run();
    if (accepted) {
        local.faceIds = FaceKeys(study, *faces);
        local.size = size->value();
    }
    EndPanel();
    return accepted;
}

void Simulation::OnLocalSize() {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (study->kind == StudyKind::Flow || study->kind == StudyKind::Cooling) {
        workspace_.Refuse(tr("Flow studies choose small elements at the walls by themselves. Use Mesh Settings to change them all."));
        return;
    }
    simulation::LocalSize local;
    local.id = editor_.Get().nextId;
    if (LocalSizePanel(*study, local, true)) {
        study->localSizes.push_back(local);
        Store(std::move(*study), local.id + 1, tr("These faces get smaller elements."));
    }
}

// --- From the browser ---

void Simulation::EditItem(int studyId, int itemId) {
    const auto* found = Find(studyId);
    if (!found) {
        return;
    }
    if (std::ranges::find(found->contacts, itemId, &simulation::Contact::id) != found->contacts.end()) {
        OnContacts(itemId);
        return;
    }
    Study study = *found;
    bool changed = false;
    if (auto* support = ById(study.supports, itemId)) {
        changed = SupportPanel(*found, *support, false);
    } else if (auto* load = ById(study.loads, itemId)) {
        changed = LoadPanel(*found, *load, false);
    } else if (auto* size = ById(study.localSizes, itemId)) {
        changed = LocalSizePanel(*found, *size, false);
    }
    if (changed) {
        Store(std::move(study), 0, tr("Changed the study."));
    }
}

void Simulation::DeleteItem(int studyId, int itemId) {
    const auto* found = Find(studyId);
    if (!found) {
        return;
    }
    Study study = *found;
    const auto is = [itemId](const auto& item) { return item.id == itemId; };
    std::erase_if(study.supports, is);
    std::erase_if(study.loads, is);
    std::erase_if(study.localSizes, is);
    std::erase_if(study.contacts, is);
    Store(std::move(study), 0, tr("Deleted it from the study. Undo brings it back."));
}

} // namespace spark3d::ui::desktop
