// The Simulate tab of the ribbon, and which of its commands suit the study.
#include "simulation.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/simulation/refine.hpp"

#include <QComboBox>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <initializer_list>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using simulation::LoadKind;
using simulation::StudyKind;
using simulation::SupportKind;

namespace {

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

} // namespace

// --- Ribbon ---

std::vector<RibbonGroup> Simulation::BuildRibbon(QWidget* parent) {
    const auto command = [this](const char* name, const QString& text, const char* icon, const QString& tip, auto run) {
        return RibbonItem{QString::fromLatin1(name), text, QString::fromLatin1(icon),
                          [this, run]() { ParameterDialog::RunCommand(&workspace_, run); }, tip};
    };
    const auto choice = [](QWidget* owner, const char* name, const QString& tip) {
        auto* box = new QComboBox(owner);
        box->setObjectName(QString::fromLatin1(name));
        box->setToolTip(tip);
        box->setMinimumWidth(150);
        box->setFocusPolicy(Qt::NoFocus);
        return box;
    };
    const auto column = [](QWidget* owner) {
        auto* layout = new QVBoxLayout(owner);
        layout->setContentsMargins(2, 2, 2, 2);
        layout->setSpacing(3);
        return layout;
    };

    auto* newStudy = MakeLargeButton(parent, command("newStudyButton", tr("New\nStudy"), "new-study",
                                                     tr("Starts a simulation of one body, or of several that touch"), [this]() { OnNewStudy(); }));
    auto* studyColumn = new QWidget(parent);
    auto* studyLayout = column(studyColumn);
    studies_ = choice(studyColumn, "studyChoice", tr("The study that is shown"));
    studyLayout->addWidget(studies_);
    studyLayout->addStretch();
    connect(studies_, &QComboBox::activated, this, [this]() { SetActive(studies_->currentData().toInt()); });
    auto* studyEdits = MakeSmallButtons(
        parent, {command("editStudyButton", tr("Edit Study"), "study-settings", tr("Changes the name, the kind and the bodies of the study"),
                         [this]() { OnEditStudy(); }),
                 command("copyStudyButton", tr("Copy Study"), "copy-study", tr("Makes a second study with the same loads and supports"),
                         [this]() { OnCopyStudy(); }),
                 command("deleteStudyButton", tr("Delete Study"), "delete-study", tr("Removes the study from the document"),
                         [this]() { OnDeleteStudy(editor_.Get().active); })});
    auto* material = MakeLargeButton(parent, command("studyMaterialButton", tr("Study\nMaterial"), "study-material",
                                                     tr("Says how stiff, strong and heavy the body is, and how it carries heat"),
                                                     [this]() { OnMaterial(); }));
    auto* contacts = MakeLargeButton(parent, command("contactsButton", tr("Contacts"), "study-contacts",
                                                     tr("Says what happens where parts touch: glued, sliding, or able to come apart"),
                                                     [this]() { OnContacts(); }));
    auto* printing = MakeLargeButton(parent, command("studyPrintingButton", tr("3D\nPrinting"), "study-printing",
                                                     tr("Says how the body is 3D printed: which way up, and how it is filled"),
                                                     [this]() { OnPrinting(); }));

    auto* printTools = MakeSmallButtons(
        parent, {command("printDirectionButton", tr("Best Direction"), "print-direction", tr("Compares the ways to lay the body on the print bed, and finds the strongest"),
                         [this]() { OnPrintDirection(); }),
                 command("reinforceButton", tr("Reinforce"), "print-reinforce", tr("Adds infill and walls until the part is strong enough"),
                         [this]() { OnReinforce(); }),
                 command("slicerFileButton", tr("Save for Slicer"), "print-slicer", tr("Saves the body with its infill for PrusaSlicer, OrcaSlicer, Bambu Studio or Cura"),
                         [this]() { OnSaveForSlicer(); })});

    const auto support = [this, command](SupportKind kind, const char* name, const char* icon, const QString& tip) {
        return command(name, tr(simulation::TitleOf(kind)), icon, tip, [this, kind]() { OnSupport(kind); });
    };
    auto* fixed = MakeLargeButton(parent, support(SupportKind::Fixed, "fixedSupportButton", "support-fixed", tr("Holds faces so that they cannot move")));
    auto* otherSupports = MakeSmallButtons(
        parent, {support(SupportKind::Frictionless, "frictionlessSupportButton", "support-frictionless", tr("Lets faces slide, but not lift off or sink in")),
                 support(SupportKind::Pin, "pinSupportButton", "support-pin", tr("Holds a round face the way a pin or a bearing does")),
                 support(SupportKind::Displacement, "displacementSupportButton", "support-displacement", tr("Moves faces by a given distance"))});

    const auto load = [this, command](LoadKind kind, const char* name, const char* icon, const QString& tip) {
        return command(name, tr(simulation::TitleOf(kind)), icon, tip, [this, kind]() { OnLoad(kind); });
    };
    auto* force = MakeLargeButton(parent, load(LoadKind::Force, "forceLoadButton", "load-force", tr("Pushes or pulls on faces")));
    auto* loads1 = MakeSmallButtons(
        parent, {load(LoadKind::Pressure, "pressureLoadButton", "load-pressure", tr("Presses against faces, as a gas or a liquid does")),
                 load(LoadKind::Bearing, "bearingLoadButton", "load-bearing", tr("Pushes on one side of a hole, as a shaft in it does")),
                 load(LoadKind::Moment, "momentLoadButton", "load-moment", tr("Twists faces around an axis"))});
    auto* loads2 = MakeSmallButtons(
        parent, {load(LoadKind::Gravity, "gravityLoadButton", "load-gravity", tr("Adds the weight of the body itself")),
                 load(LoadKind::Spin, "spinLoadButton", "load-spin", tr("Turns the whole body fast, which pulls it outward")),
                 load(LoadKind::Warming, "warmingLoadButton", "load-warming", tr("Warms or cools the whole body, so that it grows or shrinks"))});
    auto* impact = MakeLargeButton(parent, load(LoadKind::Speed, "impactButton", "load-impact", tr("Lets the bodies fall on a floor or hit each other")));
    auto* preload = MakeLargeButton(parent, load(LoadKind::Preload, "preloadButton", "load-preload", tr("Tightens a bolt before the other loads come")));
    auto* heat1 = MakeSmallButtons(
        parent, {load(LoadKind::Temperature, "temperatureLoadButton", "heat-temperature", tr("Keeps faces at a temperature")),
                 load(LoadKind::HeatFlow, "heatFlowLoadButton", "heat-flow", tr("Sends heat into faces")),
                 load(LoadKind::Convection, "convectionLoadButton", "heat-convection", tr("Cools or warms faces with air or a liquid"))});
    auto* heat2 = MakeSmallButtons(
        parent, {load(LoadKind::HeatSource, "heatSourceLoadButton", "heat-source", tr("Makes heat inside the body, as a resistor does")),
                 load(LoadKind::HeatSpot, "heatSpotLoadButton", "heat-spot", tr("Sends heat into a round spot of a face, as a part on it does"))});
    auto* wind = MakeLargeButton(parent, load(LoadKind::Wind, "windButton", "flow-wind", tr("Lets a gas or a liquid flow around the body")));
    auto* flows = MakeSmallButtons(
        parent, {load(LoadKind::FlowSpeed, "flowSpeedButton", "flow-speed", tr("Sets how fast the fluid comes in or goes out through a hole")),
                 load(LoadKind::FlowVolume, "flowVolumeButton", "flow-volume", tr("Sets how many liters per minute come in or go out through a hole")),
                 load(LoadKind::FlowPressure, "flowPressureButton", "flow-pressure", tr("Sets the pressure at a hole, or leaves it open"))});
    auto* fan = MakeLargeButton(parent, load(LoadKind::Fan, "fanButton", "cooling-fan", tr("Blows air through a round opening, to cool the parts")));
    auto* fluid = MakeLargeButton(parent, command("fluidButton", tr("Fluid"), "flow-fluid", tr("Chooses the gas or liquid that flows, or says how warm the air around parts is"),
                                                  [this]() { OnFluid(); }));

    auto* meshTools = MakeSmallButtons(
        parent, {command("meshSettingsButton", tr("Mesh Settings"), "mesh-settings", tr("Sets the size of the elements that the body is divided into"),
                         [this]() { OnMeshSettings(); }),
                 command("localSizeButton", tr("Local Size"), "mesh-local", tr("Uses smaller elements on some faces, for exact results there"),
                         [this]() { OnLocalSize(); }),
                 command("refineButton", tr("Refine"), "mesh-refine", tr("Solves again with smaller elements at the highest stress until it stays the same, and tells a real peak from a sharp corner"),
                         [this]() { OnRefine(); })});
    auto* solve = MakeLargeButton(parent, command("solveButton", tr("Simulate"), "simulate",
                                                  tr("Calculates the results of the study"), [this]() { OnSolve(); }));

    auto* lighter = MakeLargeButton(parent, command("lighterShapesButton", tr("Lighter\nShapes"), "study-lighter",
                                                    tr("Finds shapes that carry the loads with less material"), [this]() { OnLighterShapes(); }));

    auto* resultColumn = new QWidget(parent);
    auto* resultLayout = column(resultColumn);
    quantity_ = choice(resultColumn, "resultChoice", tr("What the colors show"));
    step_ = choice(resultColumn, "resultStepChoice", tr("Which shape or which moment of a print is shown"));
    scale_ = choice(resultColumn, "resultScaleChoice", tr("How much the movement is enlarged"));
    scale_->addItems({tr("Enlarged movement"), tr("Enlarged 3 times more"), tr("Actual movement"), tr("No movement")});
    flowView_ = choice(resultColumn, "flowViewChoice", tr("Where the flow is shown"));
    flowView_->addItems({tr("Flow lines"), tr("Walls"), tr("Cut across X"), tr("Cut across Y"), tr("Cut across Z")});
    cut_ = new QSlider(Qt::Horizontal, resultColumn);
    cut_->setObjectName(QStringLiteral("flowCutSlider"));
    cut_->setToolTip(tr("Moves the cut through the flow"));
    cut_->setRange(1, 99);
    cut_->setValue(50);
    cut_->setFocusPolicy(Qt::NoFocus);
    for (auto* box : {quantity_, step_, scale_, flowView_}) {
        resultLayout->addWidget(box);
        connect(box, &QComboBox::activated, this, [this, box]() {
            // The fluid stands still at the walls, so only the pressure is worth showing there. Parts have a temperature.
            const int temperature = quantity_->findData(static_cast<int>(simulation::Quantity::Temperature));
            const int pressure = temperature >= 0 ? temperature : quantity_->findData(static_cast<int>(simulation::Quantity::FlowPressure));
            const auto* solved = CurrentResult();
            if (solved && solved->result.cooling && quantity_->currentIndex() == temperature) { // The one of the air is another quantity.
                if (box == flowView_ && flowView_->currentIndex() != 1) {
                    quantity_->setCurrentIndex(quantity_->findData(static_cast<int>(simulation::Quantity::AirTemperature)));
                } else if (box == quantity_) {
                    flowView_->setCurrentIndex(1);
                }
            }
            if (box == flowView_ && flowView_->currentIndex() == 1) {
                quantity_->setCurrentIndex(pressure);
            } else if (box == quantity_ && pressure >= 0 && quantity_->currentIndex() != pressure && flowView_->currentIndex() == 1) {
                flowView_->setCurrentIndex(0);
            }
            cut_->setEnabled(flowView_->currentIndex() > 1);
            UpdateView();
        });
    }
    resultLayout->addWidget(cut_);
    connect(cut_, &QSlider::valueChanged, this, [this]() { UpdateView(); });
    partColumn_ = new QWidget(parent);
    auto* partLayout = column(partColumn_);
    part_ = choice(partColumn_, "resultPartChoice", tr("Shows one part alone, for example to see where the others touch it"));
    partLayout->addWidget(part_);
    // Below the list of parts, which a study with welds always has, so that the tab gets no wider.
    auto* weldColumn = MakeSmallButtons(partColumn_, {command("weldStrengthButton", tr("Welds"), "weld",
                                                              tr("Lists what each weld carries and how much of its strength that uses"), [this]() { OnWeldStrength(); })});
    welds_ = weldColumn->findChild<QToolButton*>(QStringLiteral("weldStrengthButton"));
    partLayout->addWidget(weldColumn);
    partLayout->addStretch();
    connect(part_, &QComboBox::activated, this, [this]() { UpdateView(); });
    curve_ = MakeLargeButton(parent, command("forceCurveButton", tr("Force\nCurve"), "impact-curve", tr("Shows how the force of the impact grows and fades"),
                                             [this]() { OnForceCurve(); }));
    const auto toggle = [this](QWidget* buttons, const char* name, bool on) {
        auto* button = buttons->findChild<QToolButton*>(QString::fromLatin1(name));
        button->setCheckable(true);
        button->setChecked(on);
        connect(button, &QToolButton::toggled, this, [this]() {
            if (!updating_) {
                UpdateView();
            }
        });
        return button;
    };
    auto* display = MakeSmallButtons(
        parent, {{QStringLiteral("showResultsButton"), tr("Show Results"), QStringLiteral("results-show"), {}, tr("Shows the results, or the model with its loads")},
                 {QStringLiteral("animateButton"), tr("Animate"), QStringLiteral("results-animate"), {}, tr("Moves the body back and forth")},
                 {QStringLiteral("extremesButton"), tr("Min and Max"), QStringLiteral("results-extremes"), {}, tr("Marks the places with the lowest and the highest value")}});
    auto* display2 = MakeSmallButtons(
        parent, {{QStringLiteral("meshLinesButton"), tr("Mesh Lines"), QStringLiteral("results-mesh"), {}, tr("Draws the edges of the elements")},
                 command("reportButton", tr("Report"), "study-report", tr("Saves the study and its results as a web page or a PDF file"),
                         [this]() { OnReport(); }),
                 command("compareStudiesButton", tr("Compare"), "study-compare", tr("Shows the results of two studies side by side"),
                         [this]() { OnCompare(); })});
    show_ = toggle(display, "showResultsButton", true);
    animate_ = toggle(display, "animateButton", false);
    extremes_ = toggle(display, "extremesButton", true);
    mesh_ = toggle(display2, "meshLinesButton", false);
    report_ = display2->findChild<QToolButton*>(QStringLiteral("reportButton"));

    const auto find = [](std::initializer_list<QWidget*> owners, const char* name) {
        for (auto* owner : owners) {
            auto* self = qobject_cast<QToolButton*>(owner);
            if (self && self->objectName() == QLatin1String(name)) {
                return self;
            }
            if (auto* child = owner->findChild<QToolButton*>(QString::fromLatin1(name))) {
                return child;
            }
        }
        return static_cast<QToolButton*>(nullptr);
    };
    for (const auto& [kind, name] : {std::pair{SupportKind::Fixed, "fixedSupportButton"}, std::pair{SupportKind::Frictionless, "frictionlessSupportButton"},
                                     std::pair{SupportKind::Pin, "pinSupportButton"}, std::pair{SupportKind::Displacement, "displacementSupportButton"}}) {
        supportButtons_.emplace_back(kind, find({fixed, otherSupports}, name));
    }
    for (const auto& [kind, name] :
         {std::pair{LoadKind::Force, "forceLoadButton"}, std::pair{LoadKind::Pressure, "pressureLoadButton"},
          std::pair{LoadKind::Bearing, "bearingLoadButton"}, std::pair{LoadKind::Moment, "momentLoadButton"},
          std::pair{LoadKind::Gravity, "gravityLoadButton"}, std::pair{LoadKind::Spin, "spinLoadButton"},
          std::pair{LoadKind::Warming, "warmingLoadButton"}, std::pair{LoadKind::Temperature, "temperatureLoadButton"},
          std::pair{LoadKind::HeatFlow, "heatFlowLoadButton"}, std::pair{LoadKind::Convection, "convectionLoadButton"},
          std::pair{LoadKind::HeatSource, "heatSourceLoadButton"}, std::pair{LoadKind::HeatSpot, "heatSpotLoadButton"},
          std::pair{LoadKind::Wind, "windButton"}, std::pair{LoadKind::Speed, "impactButton"},
          std::pair{LoadKind::FlowSpeed, "flowSpeedButton"}, std::pair{LoadKind::FlowVolume, "flowVolumeButton"},
          std::pair{LoadKind::FlowPressure, "flowPressureButton"}, std::pair{LoadKind::Fan, "fanButton"},
          std::pair{LoadKind::Preload, "preloadButton"}}) {
        loadButtons_.emplace_back(kind, find({force, loads1, loads2, impact, preload, heat1, heat2, wind, flows, fan}, name));
    }
    materialButton_ = find({material}, "studyMaterialButton");
    contactsButton_ = find({contacts}, "contactsButton");
    printingButton_ = find({printing}, "studyPrintingButton");
    printTools_ = {find({printTools}, "printDirectionButton"), find({printTools}, "reinforceButton"), find({printTools}, "slicerFileButton")};
    fluidButton_ = find({fluid}, "fluidButton");
    localSize_ = find({meshTools}, "localSizeButton");
    refine_ = find({meshTools}, "refineButton");
    auto* guide = MakeSmallButtons(parent, {{QStringLiteral("studyGuideButton"), tr("Study Guide"), QStringLiteral("study-guide"), {}, tr("Shows what the study has, what to do next, and what the results mean")}});
    BuildGuide(*guide->findChild<QToolButton*>(QStringLiteral("studyGuideButton")));
    UpdateRibbon();
    return {{tr("Study"), {newStudy, studyColumn, studyEdits, guide}, true},
            {tr("Parts"), {material, contacts}},
            {tr("3D Printing"), {printing, printTools}},
            {tr("Supports"), {fixed, otherSupports}, true},
            {tr("Loads"), {force, loads1, loads2, preload, impact}, true},
            {tr("Heat"), {heat1, heat2}},
            {tr("Flow"), {wind, flows, fan, fluid}},
            {tr("Mesh"), {meshTools}},
            {tr("Solve"), {solve, lighter}, true},
            {tr("Results"), {resultColumn, partColumn_, curve_, display, display2}, true}};
}

void Simulation::UpdateRibbon() {
    updating_ = true;
    const auto& book = editor_.Get();
    const auto* study = book.Active();
    {
        const QSignalBlocker quiet(studies_);
        studies_->clear();
        for (const auto& s : book.studies) {
            studies_->addItem(Text(s.name), s.id);
        }
        studies_->setCurrentIndex(studies_->findData(book.active));
        studies_->setEnabled(!book.studies.empty());
    }
    // Without a study, a load or support starts one for stress.
    const auto kind = study ? study->kind : StudyKind::Stress;
    for (const auto& [support, button] : supportButtons_) {
        button->setEnabled(simulation::Accepts(kind, support));
    }
    for (const auto& [load, button] : loadButtons_) {
        button->setEnabled(study ? simulation::Accepts(kind, load) : true);
    }
    materialButton_->setEnabled(kind != StudyKind::Flow);
    contactsButton_->setEnabled(simulation::TakesMoreParts(kind) && kind != StudyKind::Cooling);
    printingButton_->setEnabled(simulation::UsesPrinting(kind));
    for (auto* button : printTools_) {
        button->setEnabled(simulation::UsesPrinting(kind) && kind != StudyKind::Warping);
    }
    localSize_->setEnabled(kind != StudyKind::Flow && kind != StudyKind::Cooling);
    refine_->setEnabled(simulation::CanRefine(kind));
    fluidButton_->setEnabled(!study || kind == StudyKind::Flow || kind == StudyKind::Cooling);
    fluidButton_->setText(kind == StudyKind::Cooling ? tr("Surroundings") : tr("Fluid"));

    const auto* solved = CurrentResult();
    const QSignalBlocker quietQuantity(quantity_);
    const QSignalBlocker quietStep(step_);
    const auto wanted = quantity_->currentData();
    const int stepBefore = std::max(0, step_->currentIndex());
    const QSignalBlocker quietPart(part_);
    const auto partBefore = part_->currentData();
    part_->clear();
    quantity_->clear();
    step_->clear();
    if (solved) {
        const auto& result = solved->result;
        const bool modes = result.study.kind == StudyKind::Vibration || result.study.kind == StudyKind::Buckling;
        for (const auto q : simulation::QuantitiesOf(result, 0)) {
            quantity_->addItem(modes ? tr("Movement") : tr(simulation::TitleOf(q)), static_cast<int>(q));
        }
        quantity_->setCurrentIndex(std::max(0, quantity_->findData(wanted)));
        for (std::size_t i = 0; modes && i < result.steps.size(); ++i) {
            const QString value = Text(simulation::NumberText(result.steps[i].value));
            step_->addItem(result.study.kind == StudyKind::Vibration ? tr("Shape %1: %2 Hz").arg(i + 1).arg(value)
                                                                     : tr("Shape %1: factor %2").arg(i + 1).arg(value));
        }
        for (std::size_t i = 0; result.impact && i < result.steps.size(); ++i) {
            step_->addItem(i == 0 ? tr("Highest of all moments") : tr("After %1 ms").arg(Text(simulation::NumberText(result.steps[i].value))));
        }
        if (result.warp) {
            step_->addItems({tr("Off the print bed"), tr("Still on the print bed")});
        }
        if (simulation::ShowsUnloaded(result.study) && result.steps.size() == 2) {
            step_->addItems({tr("With the load"), tr("After the load is gone")});
        }
        step_->setCurrentIndex(std::min(stepBefore, step_->count() - 1));
        if (result.parts.size() > 1) {
            part_->addItem(tr("All parts"));
            for (const auto& part : result.parts) {
                part_->addItem(Text(part.name), Text(part.bodyId));
            }
            part_->setCurrentIndex(std::max(0, part_->findData(partBefore)));
        }
    }
    const bool moves = solved && !solved->result.steps.front().displacement.empty();
    quantity_->setEnabled(solved);
    step_->setVisible(step_->count() > 0);
    partColumn_->setVisible(part_->count() > 0);
    curve_->setVisible(solved && solved->result.impact);
    welds_->setVisible(solved && !solved->result.welds.empty());
    const bool cools = solved && solved->result.cooling;
    const bool flows = cools || (solved && solved->result.flow);
    flowView_->setItemText(1, cools ? tr("Parts") : tr("Walls"));
    if (cools && (quantity_->currentData().toInt() == static_cast<int>(simulation::Quantity::Temperature)) != (flowView_->currentIndex() == 1)) {
        const QSignalBlocker quietView(flowView_);
        flowView_->setCurrentIndex(1);
        quantity_->setCurrentIndex(quantity_->findData(static_cast<int>(simulation::Quantity::Temperature)));
    }
    scale_->setVisible(!flows);
    scale_->setEnabled(moves);
    flowView_->setVisible(flows);
    cut_->setVisible(flows);
    cut_->setEnabled(flowView_->currentIndex() > 1);
    for (auto* button : {show_, extremes_, mesh_, report_}) {
        button->setEnabled(solved);
    }
    animate_->setEnabled(moves);
    if (!moves) {
        animate_->setChecked(false);
    }
    updating_ = false;
}

} // namespace spark3d::ui::desktop
