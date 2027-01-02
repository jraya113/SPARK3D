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

/// Builds the buttons of the Simulate tab
class SimulationRibbon final : public QObject {
public:
    SimulationRibbon(Simulation& workspace, QWidget* parent) : QObject(&workspace), workspace_(workspace), parent_(parent) {}

    std::vector<RibbonGroup> Run();

private:
    RibbonItem Command(const char* name, const QString& text, const char* icon, const QString& tip, auto run);
    static QComboBox* Choice(QWidget* owner, const char* name, const QString& tip);
    static QVBoxLayout* Column(QWidget* owner);
    void BuildSetup();
    void BuildLoads();
    void BuildSolving();
    void BuildResultChoices();
    void OnBoxChosen(QComboBox* box);
    void BuildDisplay();
    QToolButton* Toggle(QWidget* buttons, const char* name, bool on);
    static QToolButton* Find(std::initializer_list<QWidget*> owners, const char* name);
    void FindLoadButtons();

    Simulation& workspace_;
    QWidget* parent_;
    QToolButton* newStudy_ = nullptr;
    QWidget* studyColumn_ = nullptr;
    QWidget* studyEdits_ = nullptr;
    QToolButton* material_ = nullptr;
    QToolButton* contacts_ = nullptr;
    QToolButton* printing_ = nullptr;
    QWidget* printTools_ = nullptr;
    QToolButton* fixed_ = nullptr;
    QWidget* otherSupports_ = nullptr;
    QToolButton* force_ = nullptr;
    QWidget* loads1_ = nullptr;
    QWidget* loads2_ = nullptr;
    QToolButton* impact_ = nullptr;
    QToolButton* preload_ = nullptr;
    QWidget* heat1_ = nullptr;
    QWidget* heat2_ = nullptr;
    QToolButton* wind_ = nullptr;
    QWidget* flows_ = nullptr;
    QToolButton* fan_ = nullptr;
    QToolButton* fluid_ = nullptr;
    QWidget* meshTools_ = nullptr;
    QToolButton* solve_ = nullptr;
    QToolButton* lighter_ = nullptr;
    QWidget* resultColumn_ = nullptr;
    QVBoxLayout* partLayout_ = nullptr;
    QWidget* display_ = nullptr;
    QWidget* display2_ = nullptr;
};

std::vector<RibbonGroup> SimulationRibbon::Run() {
    BuildSetup();

    BuildLoads();

    BuildSolving();

    BuildResultChoices();
    BuildDisplay();

    FindLoadButtons();
    workspace_.materialButton_ = Find({material_}, "studyMaterialButton");
    workspace_.contactsButton_ = Find({contacts_}, "contactsButton");
    workspace_.printingButton_ = Find({printing_}, "studyPrintingButton");
    workspace_.printTools_ = {Find({printTools_}, "printDirectionButton"), Find({printTools_}, "reinforceButton"),
                              Find({printTools_}, "slicerFileButton")};
    workspace_.fluidButton_ = Find({fluid_}, "fluidButton");
    workspace_.localSize_ = Find({meshTools_}, "localSizeButton");
    workspace_.refine_ = Find({meshTools_}, "refineButton");
    auto* guide =
        MakeSmallButtons(parent_, {{QStringLiteral("studyGuideButton"),
                                    QObject::tr("Study Guide"),
                                    QStringLiteral("study-guide"),
                                    {},
                                    QObject::tr("Shows what the study has, what to do next, and what the results mean")}});
    workspace_.BuildGuide(*guide->findChild<QToolButton*>(QStringLiteral("studyGuideButton")));
    workspace_.UpdateRibbon();
    return {{QObject::tr("Study"), {newStudy_, studyColumn_, studyEdits_, guide}, true},
            {QObject::tr("Parts"), {material_, contacts_}},
            {QObject::tr("3D Printing"), {printing_, printTools_}},
            {QObject::tr("Supports"), {fixed_, otherSupports_}, true},
            {QObject::tr("Loads"), {force_, loads1_, loads2_, preload_, impact_}, true},
            {QObject::tr("Heat"), {heat1_, heat2_}},
            {QObject::tr("Flow"), {wind_, flows_, fan_, fluid_}},
            {QObject::tr("Mesh"), {meshTools_}},
            {QObject::tr("Solve"), {solve_, lighter_}, true},
            {QObject::tr("Results"), {resultColumn_, workspace_.partColumn_, workspace_.curve_, display_, display2_}, true}};
}

RibbonItem SimulationRibbon::Command(const char* name, const QString& text, const char* icon, const QString& tip, auto run) {
    return RibbonItem{QString::fromLatin1(name), text, QString::fromLatin1(icon),
                      [this, run]() { ParameterDialog::RunCommand(&workspace_.workspace_, run); }, tip};
}

QComboBox* SimulationRibbon::Choice(QWidget* owner, const char* name, const QString& tip) {
    auto* box = new QComboBox(owner);
    box->setObjectName(QString::fromLatin1(name));
    box->setToolTip(tip);
    box->setMinimumWidth(150);
    box->setFocusPolicy(Qt::NoFocus);
    return box;
}

QVBoxLayout* SimulationRibbon::Column(QWidget* owner) {
    auto* layout = new QVBoxLayout(owner);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSpacing(3);
    return layout;
}

void SimulationRibbon::BuildSetup() {
    newStudy_ = MakeLargeButton(parent_, Command("newStudyButton", QObject::tr("New\nStudy"), "new-study",
                                                 QObject::tr("Starts a simulation of one body, or of several that touch"),
                                                 [this]() { workspace_.OnNewStudy(); }));
    studyColumn_ = new QWidget(parent_);
    auto* studyLayout = Column(studyColumn_);
    workspace_.studies_ = Choice(studyColumn_, "studyChoice", QObject::tr("The study that is shown"));
    studyLayout->addWidget(workspace_.studies_);
    studyLayout->addStretch();
    QObject::connect(workspace_.studies_, &QComboBox::activated, &workspace_,
                     [this]() { workspace_.SetActive(workspace_.studies_->currentData().toInt()); });
    studyEdits_ = MakeSmallButtons(
        parent_,
        {Command("editStudyButton", QObject::tr("Edit Study"), "study-settings",
                 QObject::tr("Changes the name, the kind and the bodies of the study"), [this]() { workspace_.OnEditStudy(); }),
         Command("copyStudyButton", QObject::tr("Copy Study"), "copy-study",
                 QObject::tr("Makes a second study with the same loads and supports"), [this]() { workspace_.OnCopyStudy(); }),
         Command("deleteStudyButton", QObject::tr("Delete Study"), "delete-study",
                 QObject::tr("Removes the study from the document"),
                 [this]() { workspace_.OnDeleteStudy(workspace_.editor_.Get().active); })});
    material_ = MakeLargeButton(parent_, Command("studyMaterialButton", QObject::tr("Study\nMaterial"), "study-material",
                                                 QObject::tr("Says how stiff, strong and heavy the body is, and how it carries heat"),
                                                 [this]() { workspace_.OnMaterial(); }));
    contacts_ = MakeLargeButton(parent_, Command("contactsButton", QObject::tr("Contacts"), "study-contacts",
                                                 QObject::tr("Says what happens where parts touch: glued, sliding, or able to come apart"),
                                                 [this]() { workspace_.OnContacts(); }));
    printing_ = MakeLargeButton(parent_, Command("studyPrintingButton", QObject::tr("3D\nPrinting"), "study-printing",
                                                 QObject::tr("Says how the body is 3D printed: which way up, and how it is filled"),
                                                 [this]() { workspace_.OnPrinting(); }));

    printTools_ = MakeSmallButtons(
        parent_,
        {Command("printDirectionButton", QObject::tr("Best Direction"), "print-direction",
                 QObject::tr("Compares the ways to lay the body on the print bed, and finds the strongest"),
                 [this]() { workspace_.OnPrintDirection(); }),
         Command("reinforceButton", QObject::tr("Reinforce"), "print-reinforce",
                 QObject::tr("Adds infill and walls until the part is strong enough"), [this]() { workspace_.OnReinforce(); }),
         Command("slicerFileButton", QObject::tr("Save for Slicer"), "print-slicer",
                 QObject::tr("Saves the body with its infill for PrusaSlicer, OrcaSlicer, Bambu Studio or Cura"),
                 [this]() { workspace_.OnSaveForSlicer(); })});
}

void SimulationRibbon::BuildLoads() {
    const auto support = [this](SupportKind kind, const char* name, const char* icon, const QString& tip) {
        return Command(name, QObject::tr(simulation::TitleOf(kind)), icon, tip, [this, kind]() { workspace_.OnSupport(kind); });
    };
    fixed_ = MakeLargeButton(parent_, support(SupportKind::Fixed, "fixedSupportButton", "support-fixed",
                                              QObject::tr("Holds faces so that they cannot move")));
    otherSupports_ =
        MakeSmallButtons(parent_, {support(SupportKind::Frictionless, "frictionlessSupportButton", "support-frictionless",
                                           QObject::tr("Lets faces slide, but not lift off or sink in")),
                                   support(SupportKind::Pin, "pinSupportButton", "support-pin",
                                           QObject::tr("Holds a round face the way a pin or a bearing does")),
                                   support(SupportKind::Displacement, "displacementSupportButton", "support-displacement",
                                           QObject::tr("Moves faces by a given distance"))});

    const auto load = [this](LoadKind kind, const char* name, const char* icon, const QString& tip) {
        return Command(name, QObject::tr(simulation::TitleOf(kind)), icon, tip, [this, kind]() { workspace_.OnLoad(kind); });
    };
    force_ = MakeLargeButton(parent_, load(LoadKind::Force, "forceLoadButton", "load-force", QObject::tr("Pushes or pulls on faces")));
    loads1_ = MakeSmallButtons(
        parent_, {load(LoadKind::Pressure, "pressureLoadButton", "load-pressure", QObject::tr("Presses against faces, as a gas or a liquid does")),
                  load(LoadKind::Bearing, "bearingLoadButton", "load-bearing", QObject::tr("Pushes on one side of a hole, as a shaft in it does")),
                  load(LoadKind::Moment, "momentLoadButton", "load-moment", QObject::tr("Twists faces around an axis"))});
    loads2_ = MakeSmallButtons(
        parent_,
        {load(LoadKind::Gravity, "gravityLoadButton", "load-gravity", QObject::tr("Adds the weight of the body itself")),
         load(LoadKind::Spin, "spinLoadButton", "load-spin", QObject::tr("Turns the whole body fast, which pulls it outward")),
         load(LoadKind::Warming, "warmingLoadButton", "load-warming",
              QObject::tr("Warms or cools the whole body, so that it grows or shrinks"))});
    impact_ = MakeLargeButton(parent_, load(LoadKind::Speed, "impactButton", "load-impact",
                                            QObject::tr("Lets the bodies fall on a floor or hit each other")));
    preload_ = MakeLargeButton(parent_, load(LoadKind::Preload, "preloadButton", "load-preload",
                                             QObject::tr("Tightens a bolt before the other loads come")));
    heat1_ = MakeSmallButtons(
        parent_, {load(LoadKind::Temperature, "temperatureLoadButton", "heat-temperature", QObject::tr("Keeps faces at a temperature")),
                  load(LoadKind::HeatFlow, "heatFlowLoadButton", "heat-flow", QObject::tr("Sends heat into faces")),
                  load(LoadKind::Convection, "convectionLoadButton", "heat-convection", QObject::tr("Cools or warms faces with air or a liquid"))});
    heat2_ = MakeSmallButtons(parent_, {load(LoadKind::HeatSource, "heatSourceLoadButton", "heat-source",
                                             QObject::tr("Makes heat inside the body, as a resistor does")),
                                        load(LoadKind::HeatSpot, "heatSpotLoadButton", "heat-spot",
                                             QObject::tr("Sends heat into a round spot of a face, as a part on it does"))});
    wind_ = MakeLargeButton(parent_, load(LoadKind::Wind, "windButton", "flow-wind", QObject::tr("Lets a gas or a liquid flow around the body")));
    flows_ = MakeSmallButtons(parent_, {load(LoadKind::FlowSpeed, "flowSpeedButton", "flow-speed",
                                             QObject::tr("Sets how fast the fluid comes in or goes out through a hole")),
                                        load(LoadKind::FlowVolume, "flowVolumeButton", "flow-volume",
                                             QObject::tr("Sets how many liters per minute come in or go out through a hole")),
                                        load(LoadKind::FlowPressure, "flowPressureButton", "flow-pressure",
                                             QObject::tr("Sets the pressure at a hole, or leaves it open"))});
    fan_ = MakeLargeButton(parent_, load(LoadKind::Fan, "fanButton", "cooling-fan",
                                         QObject::tr("Blows air through a round opening, to cool the parts")));
    fluid_ = MakeLargeButton(
        parent_, Command("fluidButton", QObject::tr("Fluid"), "flow-fluid",
                         QObject::tr("Chooses the gas or liquid that flows, or says how warm the air around parts is"),
                         [this]() { workspace_.OnFluid(); }));
}

void SimulationRibbon::BuildSolving() {
    meshTools_ = MakeSmallButtons(
        parent_,
        {Command("meshSettingsButton", QObject::tr("Mesh Settings"), "mesh-settings",
                 QObject::tr("Sets the size of the elements that the body is divided into"),
                 [this]() { workspace_.OnMeshSettings(); }),
         Command("localSizeButton", QObject::tr("Local Size"), "mesh-local",
                 QObject::tr("Uses smaller elements on some faces, for exact results there"),
                 [this]() { workspace_.OnLocalSize(); }),
         Command(
             "refineButton", QObject::tr("Refine"), "mesh-refine",
             QObject::tr(
                 "Solves again with smaller elements at the highest stress until it stays the same, and tells a real peak from a sharp corner"),
             [this]() { workspace_.OnRefine(); })});
    solve_ = MakeLargeButton(parent_, Command("solveButton", QObject::tr("Simulate"), "simulate",
                                              QObject::tr("Calculates the results of the study"), [this]() { workspace_.OnSolve(); }));

    lighter_ = MakeLargeButton(parent_, Command("lighterShapesButton", QObject::tr("Lighter\nShapes"), "study-lighter",
                                                QObject::tr("Finds shapes that carry the loads with less material"),
                                                [this]() { workspace_.OnLighterShapes(); }));
}

void SimulationRibbon::BuildResultChoices() {
    resultColumn_ = new QWidget(parent_);
    auto* resultLayout = Column(resultColumn_);
    workspace_.quantity_ = Choice(resultColumn_, "resultChoice", QObject::tr("What the colors show"));
    workspace_.step_ = Choice(resultColumn_, "resultStepChoice", QObject::tr("Which shape or which moment of a print is shown"));
    workspace_.scale_ = Choice(resultColumn_, "resultScaleChoice", QObject::tr("How much the movement is enlarged"));
    workspace_.scale_->addItems({QObject::tr("Enlarged movement"), QObject::tr("Enlarged 3 times more"),
                                 QObject::tr("Actual movement"), QObject::tr("No movement")});
    workspace_.flowView_ = Choice(resultColumn_, "flowViewChoice", QObject::tr("Where the flow is shown"));
    workspace_.flowView_->addItems({QObject::tr("Flow lines"), QObject::tr("Walls"), QObject::tr("Cut across X"),
                                    QObject::tr("Cut across Y"), QObject::tr("Cut across Z")});
    workspace_.cut_ = new QSlider(Qt::Horizontal, resultColumn_);
    workspace_.cut_->setObjectName(QStringLiteral("flowCutSlider"));
    workspace_.cut_->setToolTip(QObject::tr("Moves the cut through the flow"));
    workspace_.cut_->setRange(1, 99);
    workspace_.cut_->setValue(50);
    workspace_.cut_->setFocusPolicy(Qt::NoFocus);
    for (auto* box : {workspace_.quantity_, workspace_.step_, workspace_.scale_, workspace_.flowView_}) {
        resultLayout->addWidget(box);
        QObject::connect(box, &QComboBox::activated, &workspace_, [this, box] { OnBoxChosen(box); });
    }
    resultLayout->addWidget(workspace_.cut_);
    QObject::connect(workspace_.cut_, &QSlider::valueChanged, &workspace_, [this]() { workspace_.UpdateView(); });
    workspace_.partColumn_ = new QWidget(parent_);
    partLayout_ = Column(workspace_.partColumn_);
    workspace_.part_ = Choice(workspace_.partColumn_, "resultPartChoice",
                              QObject::tr("Shows one part alone, for example to see where the others touch it"));
    partLayout_->addWidget(workspace_.part_);
}

void SimulationRibbon::OnBoxChosen(QComboBox* box) {
    // The fluid stands still at the walls, so only the pressure is worth showing there. Parts have a temperature.
    const int temperature = workspace_.quantity_->findData(static_cast<int>(simulation::Quantity::Temperature));
    const int pressure = temperature >= 0 ? temperature : workspace_.quantity_->findData(static_cast<int>(simulation::Quantity::FlowPressure));
    const auto* solved = workspace_.CurrentResult();
    if (solved && solved->result.cooling && workspace_.quantity_->currentIndex() == temperature) { // The one of the air is another quantity.
        if (box == workspace_.flowView_ && workspace_.flowView_->currentIndex() != 1) {
            workspace_.quantity_->setCurrentIndex(workspace_.quantity_->findData(static_cast<int>(simulation::Quantity::AirTemperature)));
        } else if (box == workspace_.quantity_) {
            workspace_.flowView_->setCurrentIndex(1);
        }
    }
    if (box == workspace_.flowView_ && workspace_.flowView_->currentIndex() == 1) {
        workspace_.quantity_->setCurrentIndex(pressure);
    } else if (box == workspace_.quantity_ && pressure >= 0 && workspace_.quantity_->currentIndex() != pressure &&
               workspace_.flowView_->currentIndex() == 1) {
        workspace_.flowView_->setCurrentIndex(0);
    }
    workspace_.cut_->setEnabled(workspace_.flowView_->currentIndex() > 1);
    workspace_.UpdateView();
}

void SimulationRibbon::BuildDisplay() {
    // Below the list of parts, which a study with welds always has, so that the tab gets no wider.
    auto* weldColumn = MakeSmallButtons(
        workspace_.partColumn_, {Command("weldStrengthButton", QObject::tr("Welds"), "weld",
                                         QObject::tr("Lists what each weld carries and how much of its strength that uses"),
                                         [this]() { workspace_.OnWeldStrength(); })});
    workspace_.welds_ = weldColumn->findChild<QToolButton*>(QStringLiteral("weldStrengthButton"));
    partLayout_->addWidget(weldColumn);
    partLayout_->addStretch();
    QObject::connect(workspace_.part_, &QComboBox::activated, &workspace_, [this]() { workspace_.UpdateView(); });
    workspace_.curve_ = MakeLargeButton(parent_, Command("forceCurveButton", QObject::tr("Force\nCurve"), "impact-curve",
                                                         QObject::tr("Shows how the force of the impact grows and fades"),
                                                         [this]() { workspace_.OnForceCurve(); }));
    display_ = MakeSmallButtons(parent_, {{QStringLiteral("showResultsButton"),
                                           QObject::tr("Show Results"),
                                           QStringLiteral("results-show"),
                                           {},
                                           QObject::tr("Shows the results, or the model with its loads")},
                                          {QStringLiteral("animateButton"),
                                           QObject::tr("Animate"),
                                           QStringLiteral("results-animate"),
                                           {},
                                           QObject::tr("Moves the body back and forth")},
                                          {QStringLiteral("extremesButton"),
                                           QObject::tr("Min and Max"),
                                           QStringLiteral("results-extremes"),
                                           {},
                                           QObject::tr("Marks the places with the lowest and the highest value")}});
    display2_ = MakeSmallButtons(
        parent_,
        {{QStringLiteral("meshLinesButton"),
          QObject::tr("Mesh Lines"),
          QStringLiteral("results-mesh"),
          {},
          QObject::tr("Draws the edges of the elements")},
         Command("reportButton", QObject::tr("Report"), "study-report",
                 QObject::tr("Saves the study and its results as a web page or a PDF file"), [this]() { workspace_.OnReport(); }),
         Command("compareStudiesButton", QObject::tr("Compare"), "study-compare",
                 QObject::tr("Shows the results of two studies side by side"), [this]() { workspace_.OnCompare(); })});
    workspace_.show_ = Toggle(display_, "showResultsButton", true);
    workspace_.animate_ = Toggle(display_, "animateButton", false);
    workspace_.extremes_ = Toggle(display_, "extremesButton", true);
    workspace_.mesh_ = Toggle(display2_, "meshLinesButton", false);
    workspace_.report_ = display2_->findChild<QToolButton*>(QStringLiteral("reportButton"));
}

QToolButton* SimulationRibbon::Toggle(QWidget* buttons, const char* name, bool on) {
    auto* button = buttons->findChild<QToolButton*>(QString::fromLatin1(name));
    button->setCheckable(true);
    button->setChecked(on);
    QObject::connect(button, &QToolButton::toggled, &workspace_, [this]() {
        if (!workspace_.updating_) {
            workspace_.UpdateView();
        }
    });
    return button;
}

QToolButton* SimulationRibbon::Find(std::initializer_list<QWidget*> owners, const char* name) {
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
}

void SimulationRibbon::FindLoadButtons() {
    for (const auto& [kind, name] : {std::pair{SupportKind::Fixed, "fixedSupportButton"}, std::pair{SupportKind::Frictionless, "frictionlessSupportButton"},
                                     std::pair{SupportKind::Pin, "pinSupportButton"}, std::pair{SupportKind::Displacement, "displacementSupportButton"}}) {
        workspace_.supportButtons_.emplace_back(kind, Find({fixed_, otherSupports_}, name));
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
        workspace_.loadButtons_.emplace_back(kind, Find({force_, loads1_, loads2_, impact_, preload_, heat1_, heat2_, wind_, flows_, fan_}, name));
    }
}

std::vector<RibbonGroup> Simulation::BuildRibbon(QWidget* parent) {
    return (new SimulationRibbon(*this, parent))->Run();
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
