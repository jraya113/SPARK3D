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
    SearchWhileTyping(*choice);
    if (auto* completer = choice->completer()) {
        completer->popup()->setMinimumWidth(320); // The names are longer than the field
    }
    auto* name = panel.AddText(QStringLiteral("materialName"), tr("Name:"), Text(m.name));
    auto* young = panel.AddNumber(QStringLiteral("youngModulus"), tr("Stiffness (Young):"), tr(" MPa"), m.youngMPa, 0.0, 1.0e8, 2);
    auto* poisson = panel.AddNumber(QStringLiteral("poissonRatio"), tr("Poisson's ratio:"), {}, m.poisson, 0.0, 0.499, 3);
    auto* density = panel.AddNumber(QStringLiteral("density"), tr("Density:"), tr(" kg/m³"), m.densityKgM3, 0.0, 1.0e6, 2);
    auto* yield = panel.AddNumber(QStringLiteral("yieldStrength"), tr("Strength (yield):"), tr(" MPa"), m.yieldMPa, 0.0, 1.0e6, 2);
    auto* breaks = panel.AddNumber(QStringLiteral("breakStrength"), tr("Strength (break):"), tr(" MPa"), m.breakMPa, 0.0, 1.0e6, 2);
    auto* stretch = panel.AddNumber(QStringLiteral("breakStretch"), tr("Stretch at break:"), tr(" %"), 100.0 * m.breakStretch, 0.0, 1.0e4, 2);
    panel.SetShown(breaks, (study->kind == StudyKind::Stress && study->yields) || study->kind == StudyKind::Fatigue);
    panel.SetShown(stretch, study->kind == StudyKind::Stress && study->yields);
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
            note->setText(tr("In percent of the values along the layers. Spark Designer has no measured values for %1, so test your own prints.")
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

} // namespace spark3d::ui::desktop
