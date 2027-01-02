// The panels for the material, the print and the fluid of a study.
#include "simulation.hpp"

#include "choice_search.hpp"
#include "material_catalog.hpp"
#include "parameter_dialog.hpp"
#include "simulation_names.hpp"
#include "simulation_panel_parts.hpp"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using kernel::Vec3;
using simulation::InfillPattern;
using simulation::StudyKind;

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
    if (used.fatigue.empty()) { // Nor how often it can take a stress
        expected.fatigue.clear();
    }
    return expected == used;
}

constexpr std::array kInfillPatterns{InfillPattern::Grid,  InfillPattern::Lines,  InfillPattern::Triangles,
                                     InfillPattern::Cubic, InfillPattern::Gyroid, InfillPattern::Honeycomb};

} // namespace

/// The panel for the material of a study
class MaterialPanel {
public:
    MaterialPanel(Simulation& workspace, std::optional<simulation::Study>& study, const std::vector<std::string>& bodies,
                  std::vector<simulation::Material>& materials, std::size_t shown)
        : workspace_(workspace), study_(study), bodies_(bodies), materials_(materials), shown_(shown) {}

    void Run();

private:
    int PlaceOf(const simulation::Material& used);
    bool Own();
    const materials::Material& Picked();
    /// Values that the library does not have stay open for typing.
    void Show();
    void Fill(const simulation::Material& values);
    simulation::Material ReadMaterial();
    void ShowKnown();
    void OnBodyChosen(int next);
    void Finish();

    Simulation& workspace_;
    std::optional<simulation::Study>& study_;
    const std::vector<std::string>& bodies_;
    std::vector<simulation::Material>& materials_;
    std::size_t shown_;
    ParameterDialog panel_{QObject::tr("Study Material"), &workspace_.workspace_};
    QComboBox* body_ = nullptr;
    std::vector<materials::Material> known_;
    QStringList names_;
    QComboBox* choice_ = nullptr;
    QLineEdit* name_ = nullptr;
    ValueBox* young_ = nullptr;
    ValueBox* poisson_ = nullptr;
    ValueBox* density_ = nullptr;
    ValueBox* yield_ = nullptr;
    ValueBox* breaks_ = nullptr;
    ValueBox* stretch_ = nullptr;
    ValueBox* conductivity_ = nullptr;
    ValueBox* across_ = nullptr;
    ValueBox* expansion_ = nullptr;
    QLabel* note_ = nullptr;
};

void MaterialPanel::Run() {
    if (bodies_.size() > 1) {
        QStringList parts;
        for (const auto& id : bodies_) {
            parts << workspace_.workspace_.NameOfPart(id);
        }
        body_ = panel_.AddChoice(QStringLiteral("materialPart"), QObject::tr("Body:"), parts);
        body_->setCurrentIndex(static_cast<int>(shown_));
    }
    const auto& m = materials_[shown_];
    known_ = OwnMaterials();
    known_.insert(known_.end(), materials::Library().begin(), materials::Library().end());
    for (const auto& material : known_) {
        names_ << Text(material.name);
    }
    names_ << QObject::tr("My own values");
    choice_ = panel_.AddChoice(QStringLiteral("studyMaterial"), QObject::tr("Material:"), names_);
    choice_->setCurrentIndex(PlaceOf(m));
    SearchWhileTyping(*choice_);
    if (auto* completer = choice_->completer()) {
        completer->popup()->setMinimumWidth(320); // The names are longer than the field
    }
    name_ = panel_.AddText(QStringLiteral("materialName"), QObject::tr("Name:"), Text(m.name));
    young_ = panel_.AddNumber(QStringLiteral("youngModulus"), QObject::tr("Stiffness (Young):"), QObject::tr(" MPa"), m.youngMPa, 0.0, 1.0e8, 2);
    poisson_ = panel_.AddNumber(QStringLiteral("poissonRatio"), QObject::tr("Poisson's ratio:"), {}, m.poisson, 0.0, 0.499, 3);
    density_ = panel_.AddNumber(QStringLiteral("density"), QObject::tr("Density:"), QObject::tr(" kg/m³"), m.densityKgM3, 0.0, 1.0e6, 2);
    yield_ = panel_.AddNumber(QStringLiteral("yieldStrength"), QObject::tr("Strength (yield):"), QObject::tr(" MPa"), m.yieldMPa, 0.0, 1.0e6, 2);
    breaks_ = panel_.AddNumber(QStringLiteral("breakStrength"), QObject::tr("Strength (break):"), QObject::tr(" MPa"), m.breakMPa, 0.0, 1.0e6, 2);
    stretch_ = panel_.AddNumber(QStringLiteral("breakStretch"), QObject::tr("Stretch at break:"), QObject::tr(" %"),
                                100.0 * m.breakStretch, 0.0, 1.0e4, 2);
    panel_.SetShown(breaks_, (study_->kind == StudyKind::Stress && study_->yields) || study_->kind == StudyKind::Fatigue);
    panel_.SetShown(stretch_, study_->kind == StudyKind::Stress && study_->yields);
    conductivity_ = panel_.AddNumber(QStringLiteral("conductivity"), QObject::tr("Heat conduction:"), QObject::tr(" W/(m K)"),
                                     m.conductivityWmK, 0.0, 1.0e5, 3);
    across_ = panel_.AddNumber(QStringLiteral("acrossConductivity"), QObject::tr("Through its thickness:"),
                               QObject::tr(" W/(m K)"), m.acrossWmK, 0.0, 1.0e5, 3);
    across_->setToolTip(QObject::tr(
        "Circuit boards carry heat well along their copper layers, but badly from one side to the other. 0 is the same in all directions."));
    panel_.SetShown(across_, study_->kind == StudyKind::Cooling);
    expansion_ = panel_.AddNumber(QStringLiteral("expansion"), QObject::tr("Growth per million K:"), {}, m.expansionPerK * 1.0e6, -1000.0, 1000.0, 3);
    note_ = panel_.AddNote(QStringLiteral("materialNote"));
    Show();
    QObject::connect(choice_, &QComboBox::currentIndexChanged, &panel_, [&]() {
        if (choice_->currentIndex() < 0) {
            return;
        }
        if (!Own()) {
            Fill(simulation::FromLibrary(Picked()));
        }
        Show();
    });
    ShowKnown();
    panel_.SetCheck([&]() {
        const QString typed = choice_->currentText().trimmed();
        if (typed == choice_->itemText(choice_->currentIndex())) {
            return QString();
        }
        const int found = choice_->findText(typed, Qt::MatchFixedString);
        if (found < 0) {
            return QObject::tr("There is no material with the name %1. Choose one from the list.").arg(typed);
        }
        choice_->setCurrentIndex(found);
        return QString();
    });
    Finish();
}

int MaterialPanel::PlaceOf(const simulation::Material& used) {
    return static_cast<int>(std::ranges::find_if(known_, [&used](const auto& material) { return IsFrom(used, material); }) - known_.begin());
}

bool MaterialPanel::Own() {
    return choice_->currentIndex() == names_.size() - 1;
}

const materials::Material& MaterialPanel::Picked() {
    return known_.at(static_cast<std::size_t>(choice_->currentIndex()));
}

void MaterialPanel::Show() {
    const auto open = Own() ? OpenValues{true, true, true, true, true, true, true, true} : MissingValues(Picked());
    name_->setEnabled(Own());
    young_->setEnabled(open.young);
    poisson_->setEnabled(open.poisson);
    density_->setEnabled(open.density);
    yield_->setEnabled(open.yield);
    conductivity_->setEnabled(open.conductivity);
    across_->setEnabled(Own());
    expansion_->setEnabled(open.expansion);
    breaks_->setEnabled(open.breakStrength);
    stretch_->setEnabled(open.breakStretch);
    QStringList text;
    if (!Own() && (Picked().category == "Wood" || Picked().category == "Timber and Panels" || Picked().category == "Composite")) {
        text << QObject::tr("Calculated as equally stiff in all directions, but it is weaker across the grain or the fibers.");
    }
    if (!Own() && (open.young || open.poisson || open.yield || open.conductivity || open.expansion)) {
        text << QObject::tr("The fields that you can fill in have no known value. 0 means not known.");
    }
    if (!Own() && open.poisson) {
        text << QObject::tr("Without one, Poisson's ratio is taken as 0.3.");
    }
    if (!Own() && !Picked().note.empty()) {
        text << Text(Picked().note); // Such as values that are only typical
    }
    note_->setText(text.join(QLatin1Char(' ')));
    note_->setVisible(!text.isEmpty());
}

void MaterialPanel::Fill(const simulation::Material& values) {
    name_->setText(Text(values.name));
    young_->setValue(values.youngMPa);
    poisson_->setValue(values.poisson);
    density_->setValue(values.densityKgM3);
    yield_->setValue(values.yieldMPa);
    breaks_->setValue(values.breakMPa);
    stretch_->setValue(100.0 * values.breakStretch);
    conductivity_->setValue(values.conductivityWmK);
    across_->setValue(values.acrossWmK);
    expansion_->setValue(values.expansionPerK * 1.0e6);
}

simulation::Material MaterialPanel::ReadMaterial() {
    simulation::Material now = materials_[shown_];
    const auto open = Own() ? OpenValues{true, true, true, true, true, true, true, true} : MissingValues(Picked());
    if (Own()) {
        const QString typed = name_->text().trimmed();
        now.name = typed.isEmpty() ? QObject::tr("My own values").toStdString() : typed.toStdString();
    } else {
        now = simulation::FromLibrary(Picked()); // With all digits
    }
    const auto take = [](bool typed, double& value, double entered) { value = typed ? entered : value; };
    take(open.young, now.youngMPa, young_->value());
    take(open.poisson, now.poisson, poisson_->value());
    take(open.density, now.densityKgM3, density_->value());
    take(open.yield, now.yieldMPa, yield_->value());
    take(open.breakStrength, now.breakMPa, breaks_->value());
    take(open.breakStretch, now.breakStretch, stretch_->value() / 100.0);
    take(Own(), now.acrossWmK, across_->value());
    take(open.conductivity, now.conductivityWmK, conductivity_->value());
    take(open.expansion, now.expansionPerK, expansion_->value() * 1.0e-6);
    return now;
}

void MaterialPanel::ShowKnown() {
    if (body_) {
        QObject::connect(body_, &QComboBox::currentIndexChanged, &panel_, [this](int next) { OnBodyChosen(next); });
    }
}

void MaterialPanel::OnBodyChosen(int next) {
    // The text of the field can be one that is not in the list. The material before it then stays.
    if (choice_->currentIndex() >= 0) {
        materials_[shown_] = ReadMaterial();
    }
    shown_ = static_cast<std::size_t>(std::max(next, 0));
    const auto values = materials_[shown_];
    {
        const QSignalBlocker quiet(choice_);
        choice_->setCurrentIndex(PlaceOf(values));
        choice_->setEditText(choice_->itemText(choice_->currentIndex()));
    }
    Fill(values);
    Show();
}

void MaterialPanel::Finish() {
    if (!panel_.Run()) {
        workspace_.EndPanel();
        return;
    }
    const std::string nameBefore = study_->material.name;
    materials_[shown_] = ReadMaterial();
    study_->material = materials_.front();
    for (std::size_t i = 1; i < materials_.size(); ++i) {
        study_->others[i - 1].material = materials_[i];
    }
    if (study_->material.name != nameBefore) {
        UseCommonHeat(*study_);
    }
    const QString name2 = Text(materials_[shown_].name);
    const QString message =
        bodies_.size() == 1
            ? QObject::tr("The study uses %1.").arg(name2)
            : QObject::tr("The study uses %1 for %2.").arg(name2, workspace_.workspace_.NameOfPart(bodies_[shown_]));
    workspace_.EndPanel();
    workspace_.Store(std::move(*study_), 0, message);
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
    MaterialPanel(*this, study, bodies, materials, shown).Run();
}

/// The panel for how a part is printed
class PrintingPanel {
public:
    PrintingPanel(Simulation& workspace, std::optional<simulation::Study>& study,
                  const std::vector<simulation::LayerPreset>& presets, const simulation::LayerPreset* measured,
                  simulation::Printing& p, bool first)
        : workspace_(workspace), study_(study), presets_(presets), measured_(measured), p_(p), first_(first) {}

    void Run();

private:
    void AskDirection();
    void AskLayers();
    ValueBox* Percent(const char* name, const QString& label, double value, double least);
    void AskFilling();
    bool Own();
    void Show();
    simulation::Printing ReadPrinting();

    Simulation& workspace_;
    std::optional<simulation::Study>& study_;
    const std::vector<simulation::LayerPreset>& presets_;
    const simulation::LayerPreset* measured_;
    simulation::Printing& p_;
    bool first_;
    ParameterDialog panel_{QObject::tr("3D Printing"), &workspace_.workspace_};
    QCheckBox* on_ = nullptr;
    QComboBox* up_ = nullptr;
    std::array<QDoubleSpinBox*, 3> parts_{};
    QComboBox* layers_ = nullptr;
    ValueBox* stiffness_ = nullptr;
    ValueBox* strength_ = nullptr;
    ValueBox* shear_ = nullptr;
    QLabel* note_ = nullptr;
    ValueBox* infill_ = nullptr;
    QComboBox* pattern_ = nullptr;
    ValueBox* angle_ = nullptr;
    ValueBox* wall_ = nullptr;
    ValueBox* flat_ = nullptr;
    QCheckBox* denser_ = nullptr;
    bool warps_ = false;
    ValueBox* sets_ = nullptr;
    ValueBox* bed_ = nullptr;
    ValueBox* air_ = nullptr;
    ValueBox* grip_ = nullptr;
};

void PrintingPanel::Run() {
    on_ = panel_.AddCheck(QStringLiteral("printed"), QObject::tr("The body is 3D printed"), p_.on || first_);

    AskDirection();

    AskLayers();

    AskFilling();

    QObject::connect(on_, &QCheckBox::toggled, &panel_, [this]() { Show(); });
    QObject::connect(up_, &QComboBox::currentIndexChanged, &panel_, [this]() { Show(); });
    QObject::connect(infill_, &QDoubleSpinBox::valueChanged, &panel_, [this]() { Show(); });
    QObject::connect(layers_, &QComboBox::currentIndexChanged, &panel_, [&]() {
        if (!Own()) {
            const auto& known = presets_.at(static_cast<std::size_t>(layers_->currentIndex()));
            stiffness_->setValue(100.0 * known.stiffness);
            strength_->setValue(100.0 * known.strength);
            shear_->setValue(100.0 * known.shear);
        }
        Show();
    });
    Show();

    panel_.SetCheck([&]() {
        const auto now = ReadPrinting();
        const auto problem = now.on ? simulation::ProblemWith(now) : std::string();
        return problem.empty() ? QString() : Text(problem + ".");
    });
    const bool accepted = panel_.Run();
    if (accepted) {
        p_ = ReadPrinting();
    }
    workspace_.EndPanel();
    if (accepted) {
        const QString message = p_.on ? QObject::tr("The study takes the body as 3D printed.")
                                      : QObject::tr("The study takes the body as solid, not printed.");
        workspace_.Store(std::move(*study_), 0, message);
    }
}

void PrintingPanel::AskDirection() {
    up_ = panel_.AddChoice(QStringLiteral("printUp"), QObject::tr("Upward:"),
                           {QObject::tr("X"), QObject::tr("-X"), QObject::tr("Y"), QObject::tr("-Y"), QObject::tr("Z"),
                            QObject::tr("-Z"), QObject::tr("Other direction")});
    const std::array values{p_.up.x, p_.up.y, p_.up.z};
    for (std::size_t i = 0; i < 3; ++i) {
        const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
        parts_[i] = panel_.AddNumber(QStringLiteral("printUp%1").arg(axis), QObject::tr("%1 part:").arg(axis), {}, values[i], -1.0e6, 1.0e6, 4);
    }
    const auto axis = std::ranges::find_if(kAxes, [this](const Vec3& a) { return a.x == p_.up.x && a.y == p_.up.y && a.z == p_.up.z; });
    up_->setCurrentIndex(static_cast<int>(axis - kAxes.begin())); // The last entry when it is none of them
}

void PrintingPanel::AskLayers() {
    QStringList names;
    int current = static_cast<int>(presets_.size());
    for (const auto& known : presets_) {
        if (known.stiffness == p_.layerStiffness && known.strength == p_.layerStrength && known.shear == p_.layerShear &&
            (!measured_ || measured_ == &known)) {
            current = static_cast<int>(names.size());
        }
        names << QString::fromUtf8(known.name);
    }
    names << QObject::tr("My own values");
    layers_ = panel_.AddChoice(QStringLiteral("layerValues"), QObject::tr("Between the layers:"), names);
    layers_->setCurrentIndex(current);
    stiffness_ = Percent("layerStiffness", QObject::tr("Stiffness:"), p_.layerStiffness, 1.0);
    strength_ = Percent("layerStrength", QObject::tr("Strength:"), p_.layerStrength, 1.0);
    shear_ = Percent("layerShear", QObject::tr("Shear strength:"), p_.layerShear, 1.0);
    note_ = panel_.AddNote(QStringLiteral("layerNote"));
}

ValueBox* PrintingPanel::Percent(const char* name, const QString& label, double value, double least) {
    return panel_.AddNumber(QString::fromLatin1(name), label, QObject::tr(" %"), 100.0 * value, least, 100.0, 1);
}

void PrintingPanel::AskFilling() {
    infill_ = Percent("infill", QObject::tr("Infill:"), p_.infill, 5.0);
    QStringList patterns;
    for (const auto pattern : kInfillPatterns) {
        patterns << QObject::tr(simulation::TitleOf(pattern));
    }
    pattern_ = panel_.AddChoice(QStringLiteral("infillPattern"), QObject::tr("Pattern:"), patterns);
    pattern_->setCurrentIndex(static_cast<int>(std::ranges::find(kInfillPatterns, p_.pattern) - kInfillPatterns.begin()));
    angle_ = panel_.AddAngle(QStringLiteral("infillAngle"), QObject::tr("Infill angle:"), p_.infillAngle, -360.0, 360.0);
    wall_ = panel_.AddLength(QStringLiteral("printWall"), QObject::tr("Wall thickness:"), p_.wall, 0.0, 1000.0);
    flat_ = panel_.AddLength(QStringLiteral("printTop"), QObject::tr("Top and bottom:"), p_.topAndBottom, 0.0, 1000.0);
    denser_ = panel_.AddCheck(QStringLiteral("keepDenser"), QObject::tr("Keep the denser infill where the load is high"), true);
    warps_ = study_->kind == StudyKind::Warping;
    const auto celsius = [this](const char* name, const QString& label, double value) {
        return panel_.AddNumber(QString::fromLatin1(name), label, QObject::tr(" °C"), value, -50.0, 500.0, 1);
    };
    sets_ = celsius("plasticSets", QObject::tr("Plastic sets at:"), p_.heat.sets);
    bed_ = celsius("printBed", QObject::tr("Print bed:"), p_.heat.bed);
    air_ = celsius("printAir", QObject::tr("Air around the part:"), p_.heat.air);
    grip_ = panel_.AddNumber(QStringLiteral("bedGrip"), QObject::tr("Bed lets go at:"), QObject::tr(" MPa"), p_.heat.grip, 0.0, 1000.0, 3);
    grip_->setSpecialValueText(QObject::tr("Never"));
    panel_.AddNote(QStringLiteral("printNote"))
        ->setText(QObject::tr("An estimate. The printer, the temperature and the brand of the plastic change the real strength."));
}

bool PrintingPanel::Own() {
    return layers_->currentIndex() == static_cast<int>(presets_.size());
}

void PrintingPanel::Show() {
    const bool active = on_->isChecked();
    const bool filled = active && infill_->value() < 100.0;
    for (QWidget* input : std::initializer_list<QWidget*>{up_, layers_, stiffness_, strength_, shear_, infill_}) {
        panel_.SetShown(input, active);
    }
    for (auto* part : parts_) {
        panel_.SetShown(part, active && up_->currentIndex() == static_cast<int>(kAxes.size()));
    }
    for (QWidget* input : std::initializer_list<QWidget*>{pattern_, angle_, wall_, flat_}) {
        panel_.SetShown(input, filled);
    }
    panel_.SetShown(denser_, filled && !p_.denser.IsEmpty());
    for (QWidget* input : std::initializer_list<QWidget*>{sets_, bed_, air_, grip_}) {
        panel_.SetShown(input, active && warps_);
    }
    for (auto* input : {stiffness_, strength_, shear_}) {
        input->setEnabled(Own());
    }
    if (!Own()) {
        note_->setText(QObject::tr("Measured. In percent of the values along the layers. Source: %1.")
                           .arg(QString::fromUtf8(presets_.at(static_cast<std::size_t>(layers_->currentIndex())).source)));
    } else if (!measured_) {
        note_->setText(QObject::tr("In percent of the values along the layers. Spark Designer has no measured values for %1, so test your own prints.")
                           .arg(study_->material.name.empty() ? QObject::tr("this material") : Text(study_->material.name)));
    } else {
        note_->setText(QObject::tr("In percent of the values along the layers."));
    }
    note_->setVisible(active);
}

simulation::Printing PrintingPanel::ReadPrinting() {
    simulation::Printing now = p_;
    now.on = on_->isChecked();
    const auto choice = static_cast<std::size_t>(up_->currentIndex());
    now.up = choice < kAxes.size() ? kAxes.at(choice) : Vec3{parts_[0]->value(), parts_[1]->value(), parts_[2]->value()};
    if (Own()) {
        now.layerStiffness = stiffness_->value() / 100.0;
        now.layerStrength = strength_->value() / 100.0;
        now.layerShear = shear_->value() / 100.0;
    } else {
        const auto& known = presets_.at(static_cast<std::size_t>(layers_->currentIndex()));
        now.layerStiffness = known.stiffness;
        now.layerStrength = known.strength;
        now.layerShear = known.shear;
    }
    now.infill = infill_->value() / 100.0;
    now.pattern = kInfillPatterns.at(static_cast<std::size_t>(pattern_->currentIndex()));
    now.infillAngle = angle_->value();
    now.wall = wall_->value();
    now.topAndBottom = flat_->value();
    now.heat.sets = sets_->value();
    now.heat.bed = bed_->value();
    now.heat.air = air_->value();
    now.heat.grip = grip_->value();
    const auto smallest = std::ranges::min_element(now.denser.densities);
    if (!denser_->isChecked() || now.pattern != p_.pattern || (smallest != now.denser.densities.end() && *smallest <= now.infill)) {
        now.denser = {}; // It was made for another infill.
    }
    return now;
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
    PrintingPanel(*this, study, presets, measured, p, first).Run();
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

} // namespace spark3d::ui::desktop
